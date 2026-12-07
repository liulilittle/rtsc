

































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
## Batch941: independent failure-path audit [~]
- [x] Two independent audit agents delivered executable red assertions, reproduction commands, mutation controls, exact path/line evidence, and a falsification record for D.
- [x] Bidirectional consultation selected A, B, C1, and C2 as the implementation scope; D was withdrawn after counter-evidence.
- [~] Independent execution agents A and B delivered product/test changes; C1 delivered DVC bool propagation and was deleted after independent source review. A was deleted after its final read-only close report. Shared build output remains coordinated off because concurrent MSBuild activity caused LNK1104. C2 is now executing against the C1 return-value contract.
- [x] C1 interface closure received, C1 execution session deleted, and C2 dispatched with the bool-contract handoff.
- [~] C2 has prepared three failure tests and is implementing the product rollback without using the shared build directory.
- [ ] Obtain two auditor reviews and an independent acceptance run.
- [~] Two new independent review agents dispatched for A/B and C1/C2; both received each other's session ID for bidirectional consultation.
- [~] Review AI-1 was reported silent-dead; get_goal still showed its original session busy/pending, so the original A/B review task was directly resumed by prompt and the partner was notified.
- [!] Review AI-2 rejected overall C1/C2 approval and identified unresolved RDPEI/RDPGFX/DisplayControl consumers, asynchronous USB success/rollback semantics, control reply recovery, and B old-handler deletion semantics.
- [x] Dual review completed with unanimous objections retained; reviewers were dissolved after their reports.
- [~] Rework B old-handler deletion is complete with isolated red/green/mutation evidence and B was dissolved; C1 has RDPEI 18/147/0, RDPGFX 79/571/0, DisplayControl 18/111/0 in isolated Release targets. C1 focused mutation red/restore green is pending. C2 waits for GUI write scope and C1 close.
- [x] Rework contract with mutually exclusive write scopes and red/mutation requirements recorded in docs/spec/batch941-rework-contract.md.
- [ ] Complete rework red/green mutations, C2 async commit and close/control recovery, then independent acceptance, C0, impact tests, W8 and final review.

## Batch942 final state (2026-12-02)

用户报告：UI 性能差、功能不完善、各种变形、连接远程桌面后拖动窗口严重撕裂/闪烁。

- [x] 撕裂根因修复：脏行直接写 front_bits_，两处 front/back swap 删除（window_win32.cpp:484）。真实窗口 GetPixel 红证（r==255 got 40）已转绿。
- [x] 变形修复：fit 用单一因子 s=min(ratio_x,ratio_y) 赋给两轴，不反算（view.cpp:79-90）；四几何实测 |sx-sy|=0。
- [x] 采样：放大双线性 + 缩小区域平均 + 1:1 精确（Resample::kBilinear；偏离条目 D-5 先于改码）。
- [x] 黑边：四条 bar 清黑并纳入 present 矩形；present 外无被绘制像素。
- [x] 指针：1px 移动不再整屏标脏；多屏脏区改用 DrawCursor 坐标系并减热点。
- [x] 性能：分带并行 ≥4 带，四几何 4.24/6.89/4.16/3.29 ms（预算 16.7 ms）。
- [x] 多矩形脏区（kMaxDirtyRegions=8）：d=1736 两个 64x64 更新返回 2 个矩形、放大 1.000x（owner 拒绝降级项）。
- [x] 平移：zoom>1 可达四角且不露黑边；删钳位上界即刻变红（owner 拒绝降级项）。
- [x] batch941 C2 残留闭合：gui_usb_count_uses_confirmed_add_device_event 通过；rtsc_ui_tests 0 fail。
- [x] 本地垃圾清理：build 3383.5 MB → 75.7 MB；根目录只剩 5 个受版本控制文件；隔离树成果先保全到 evidence/batch941-c2-isolated-preserved/ 再删除。
- [ ] 待验证（W5）：真实 RDP 拖动现场逐帧证据、A-5 D2D 像素级、D2D 设备丢失真实触发、慢机性能。

## Batch942 acceptance baseline (final audit, 2026-12-02)

- C0：--clean-first 全量构建，0 error / 0 warning（/W4 /WX）。
- 10 套件：652 tests / 17443 checks / 0 fail / 0 SKIP。
- 15 条验收断言全部存在且 PASS；11 条实现级断言经独立变异双向验证。

## Batch942-U6 complete (2026-11-08)

- [x] Connection-bar glyph font now DPI-scaled: persistent HFONT (CreateBarFont), height from bar_.button_size(), rebuilt on WM_DPICHANGED, deleted in Destroy, selected in PaintConnectionBar (covers both GDI DC and D2D overlay DIB). Red proof 3 FAIL before code; green 141/827/0; 5 mutations each red; C0 clean; C10 8 suites/517 tests/0 fail.
- [ ] W5 remaining: live RDP drag pixel evidence, A-5 D2D overlay pixels, D2D device-loss injection, slow-machine perf gate.
## Batch942 live verification (2026-11-20)

- [x] U4 usage text reconciled with the fit default (red/green/mutation done).
- [x] Live loopback GUI session captured: 1:1, fit+black bars, zoom 200% bilinear, both dialog tabs (evidence/batch942-live/).
- [ ] W5 remaining: dragging a remote window inside the session; pan at zoom>1 visual; D2D overlay pixels; D2D device loss; slow-machine perf gate.
## Batch942-V1 vsync (2026-11-20)

- [x] D2D presenter no longer opts out of the display refresh (PRESENT_OPTIONS_NONE); red/green/mutation done; C0 and C10 clean.
- [ ] W5: visual confirmation of no tearing while dragging a remote window (needs a real remote Windows desktop).
## Batch942-V2 frame pacing (2026-11-20)

- [x] One present per frame: Window::EndFrame added, D2D Present uploads only, GUI flushes once after all dirty regions. Red/green/mutation done; C0 and C10 clean.
- [ ] W5: visual confirmation on a real remote desktop (needs the user or a dedicated test machine).
## Batch942-V3 WM_PAINT single present (2026-11-20)

- [x] One present per WM_PAINT (bar helper stages only). Red/green/two mutations done; C0 and C10 clean.
- [ ] W5: visual confirmation on a real remote desktop (user or dedicated machine).
## Batch942-V4 (2026-11-20)

- [x] Repaint split into staged/presenting forms; WM_PAINT stages only. Red 3 checks, green 142/840, MUT-V4 red, C0 0/0, C10 582/17078/0.
- [ ] Known gap: the frame-skip short-circuit in RepaintStaged has no probe.
- [ ] W5: live visual confirmation on a real remote desktop.
## batch928 (2026-11-20)

- [x] Failure reports: single ReportFailure entry, --ui-debug-port suppresses the modal box, dark themed dialog replaces MessageBoxW (17 sites cleared).
- [ ] W5: verify the themed dialog's appearance visually in a normal (non-debug) run.
## batch943 (2026-12-02)

- [x] Tab switch no longer flashes white: dark class background brush + WM_SETREDRAW freeze + one RedrawWindow. Red 5 checks, green 86/492/0, MUT-A 2 checks red, MUT-B 1 check red, C0 0/0, ctest 116/116.
- [x] Live evidence evidence/batch943-tab/ (3 frames, white pixel ratio 0.34-0.56%, phash distance 3/64 after 20 switches).
- [ ] Idle CPU in the synthetic test-pattern session: measured 100% with kReadTimeoutMs 2/16/200/1000, loops 334-736/s and process IO reads 0, so select is not waiting. Not reproduced against a real Windows RDP host yet; needs a real target to confirm before changing the transport wait.
## batch943 CPU (2026-12-02)

- [x] Inbound volume is now measurable: Client::inbound_bytes_total() exposed as "inbound_bytes_total" in the debug state. Measured 41 MB per 8 s with the test-pattern server, which re-sends the whole 1280x1024 desktop every second by design (kRefreshInterval = 1000 ms).
- [x] RDP6 decode scratch reuse: red (missing symbol), green 32/21199/0, mutation back to per-call vectors turns it red. Measured idle CPU 109% -> 89.8%.
- [ ] Open: the fps line reports render 19.69-23.42 ms per frame at 10 frames/s with dirty 1280x106, i.e. about 147 ns per pixel, far above memcpy speed. Locate the excess in the resample path next.
## batch943 (2026-12-02, fps metric)

- [x] fps render/present cost now reported per render call (fps_render_calls), not per frame. Measured truth: render 1.21-1.36 ms/call, present 0.07-0.09 ms/call, 4-5 calls/s -> rendering is ~0.6% of a core, not the idle-CPU cause.
- [x] 32-bpp raw bitmap decode measured at 2.519 ms for 1280x1024 (3 GB/s effective), so the decoder is not the idle-CPU cause either.
- [ ] Open: UpdateBitmapData::parse copies each band's payload (output.cpp:225 assign), 320 bands per frame = ~5 MB copied twice per second. Verify whether this dominates the 730 loops/s.
## batch943 (2026-12-02, CPU attribution)

- [x] Session CPU split is now measurable in-product: read_ms/read_calls (transport) and pump_decode_ms/pump_data_calls (decode), plus inbound/outbound byte totals.
- [x] Measured: transport.Read = 95.5% of a core (select 2-7 ms/s, recv 963-972 ms/s at ~330 calls/s), decode 3.3%, render 0.6%.
- [x] Falsified: read-timeout value, timeBeginPeriod period, blocking vs non-blocking socket, read chunk size, RDP6 scratch allocation (fixed, 18% win), resample cost.
- [ ] Not verified on a real Windows RDP host: the test-pattern server re-sends the whole desktop every second by design, so the measured idle CPU is an artifact of the synthetic peer.
## batch943 (2026-12-03, idle CPU root cause FOUND)

- [x] Root cause: wasapi_render.cpp PlaybackThread spun on an empty queue (bare `continue`). Fixed with a condition-variable wait plus notify on Submit/Stop.
- [x] Evidence: connected session with CLI credentials and no debug port read 103.9% before, 5.3% after (6.6% with the original 16KB read chunk restored); thread attribution showed one 99.2% thread before, 5.3% on the main thread after.
- [x] Red/green/mutation: new test wasapi_render_playback_thread_waits_instead_of_spinning, 2 checks red before the fix, 37 green after, 2 red again with cv_.wait deleted.
- [x] Reverted two unproven changes: non-blocking socket + Write retry in winsock_transport, and kReadChunk 262144 (measured 98.4%, no gain).
- [ ] Still unverified: tearing under a real Windows RDP host, and the appearance/"ugly" work.
## batch944 (2026-12-03, connection dialog visual defects)

- [x] Toggle boundary contrast 1.45:1 -> 3.09:1 (kRgbCheckBorder #6B6B6B). Red 2 checks, green 512/0, mutation back to #3A3A3A turns it red.
- [x] Resource toggles form a real 144-pixel grid; measured before 20.7/135.3/207.3, 20.7/154, 20.7/103.3/186 and after 20.7/116.7/212.7 on all three rows.
- [x] C0 0/0, ctest 116/116, evidence in evidence/batch944-contrast/.
- [ ] Remaining from the goal: tearing verification on a real Windows RDP host, and the rest of "features incomplete".
## batch945 (2026-12-03, connection bar hover feedback)

- [x] The fullscreen bar had no hover state: WM_MOUSEMOVE invalidated it but the paint never knew the pointer position. Added bar_hover_button_, hit-test on move, per-state brush, reset on hide.
- [x] Red 5 checks, green 857/0, mutation A (hover tone back to rest) 1 check red, mutation B (drop the HitTest record) 1 check red.
- [ ] Unverified: the bar only shows in fullscreen and the debug channel has no fullscreen command, so there is no live visual evidence.
## batch946 (2026-12-03, DISP resize loop hypothesis)

- [x] Falsified on the synthetic server: resize to 900x700 left the desktop at 1280x1024 with the viewport steady at 900x700 across three states. The synthetic peer does not implement Display Control, so real-server behaviour remains unverified.
## batch947 (2026-12-03, Gfx vs classic pixel diff)

- [x] RDPGFX and classic bitmap-update paths decode to byte-identical surfaces: 1,310,720 pixels, 0 differing, 0 max channel delta. Evidence: evidence/batch947-func/pixel-diff.txt.
- [x] Eliminated this round: DISP resize loop (batch946), 16 ms frame cap (matches 60 Hz), screenshot encoder (exact 1280x1024/32bpp size), reconnect resets (all channels), menu command table (14 entries), capability doc items (spec ambiguities, not gaps).
- [x] No product change made: no provable defect was found. Next: need a real Windows RDP host or a concrete feature the user names as missing.
## batch948 (2026-12-03, menu popup contrast)

- [x] Found: MIM_BACKGROUND tinted the popup #1E1F24 while menu glyphs stay COLOR_MENUTEXT (measured black), i.e. 1.28:1 contrast and unreadable labels.
- [x] First fix (SetWindowTheme DarkMode_Explorer) proven ineffective and reverted: AppsUseLightTheme=1, OpenThemeData(hwnd,"DarkMode_Explorer")=null while "::Menu" resolves, and the process never calls SetPreferredAppMode.
- [x] Final fix: popup keeps the system palette (readable), dead menu_background_ member removed. Red under mutation (2 checks), green at 856 checks.
- [x] False-green guard fixed: the test now scans code lines and skips // comments, otherwise its own explanatory comment satisfies the search.
- [ ] Unverified: the popup's real appearance. Two screenshot attempts crossed the window-only capture limit and captured the user's desktop; images deleted, method abandoned.

## batch949 (2026-11-08, dialog surface consistency)

- [x] Help and connection-info dialogs registered COLOR_BTNFACE and set no dark DWM frame while connect/error are self-drawn #1E1F24: the user opened Help from a dark session and got a light system window.
- [x] Both now share the surface: #1E1F24 class brush, ApplyDarkFrame (DWM 20 dark caption + 33 rounded), WM_CTLCOLORSTATIC light glyph (#F5F5F5 at 15.09:1 on the dark surface, was 1.28:1 black).
- [x] Red: gui_dialogs_share_one_surface_style 4 checks; gui_dialog_class_brush_outlives_the_class 4 checks. Green 528/0. Mutations: restore COLOR_BTNFACE, delete the ApplyDarkFrame call, make the brush an instance member - each red.
- [x] Defect I introduced and then caught: the first cut made the class brush a dialog member that the destructor deleted. WNDCLASS::hbrBackground is kept by pointer, the class registers once and is never unregistered, so the second invocation erases with a dangling GDI handle. Fixed with a function-local static (process lifetime).
- [ ] Unverified: the real appearance of the two dialogs. Window-level capture is not available for a modal dialog without crossing the desktop-capture ban, so this stays structural evidence only.
- [ ] Still open from the goal: tearing on a real Windows RDP host (needs a reachable host) and the concrete "features incomplete" items (needs the user to name them).

## batch950（2026-08-11，记忆编码损坏修复）
- [x] 四个记忆文件共 669 行含 U+FFFD：中文部分被不可逆破坏，而路径/标识符/数字/英文结论尚存。源头追到提交 f7b8d97（2026-11-27 的 TAB 切换轮次），HEAD 中共 10271 个替换字符。
- [x] 把损坏行移入 .opencode/encoding-damaged-archive.md（ASCII 载荷原样保留，不猜中文），不伪造记忆。清理前副本在 .opencode/backups/<file>.20261203-083144。
- [x] 新增守卫 agent_memory_files_stay_valid_utf8：红证 4 checks FAIL；修复后 536 checks 0 fail；变异（向 plan.md 注入一个 U+FFFD）1 check FAIL；恢复后全绿。
- [x] 守卫首版是假绿：用 range-for 的 &c - text.data()（字节偏移）当索引，循环体从不命中。改成按下标比较字节后变异才变红。
- [ ] 未验证：本轮没有产品改动，修复的是规则要求我维护的工作记忆。

## batch951（2026-11-08，D2D 覆盖层几何）
- [x] 缺陷：DrawFrame 把整个窗口矩形传给两次 DrawBitmap，Compose() 上传的连接栏条带（surface.width() × 栏高）被拉伸到整个客户区；RTSC_RENDER=d2d 路径上深色栏条带盖住远程画面。overlay_width_/overlay_height_ 在上传时记录，绘制时从未读取。
- [x] 修复：覆盖层按这两个尺寸构造矩形，绘制在客户区左上角，与 PaintConnectionBarToDib 实际绘制条带的位置一致。
- [x] 红证 3 checks FAIL；绿证 85 checks 0 fail；变异两组（改回 area、宽度减半）各自变红。首版断言只查标识符是否出现，宽度减半那组仍绿，已收紧为锁定矩形表达式。
- [ ] 未验证：d2d 的真实观感（RTSC_RENDER=d2d 是环境变量开关，活动会话的窗口级截图不在可取范围）。
- [ ] 仍然开放：真机撕裂（需可达 RDP 主机）与“功能不完善”的具体项（需用户指名）。

## batch953（2026-11-08，帧不变量）
- [x] 证伪：主窗口类未设 hbrBackground 不会导致白闪。微软文档明确 NULL 时系统不擦除、由应用自行绘制；RTSC 任何路径都不画白。此假设关闭，不改为缺陷。
- [x] 新增 view_band_split_is_byte_identical_to_single_band：带分块（最多 16 线程）与单块逐字节一致。变异（行范围少一行）报 19 处空隙，每处 300–19200 像素。
- [x] 新增 view_partial_repaint_matches_the_full_frame：三条独立判据——报告矩形内与整帧一致、矩形外未被写、报告矩形覆盖脏区域映射出的全部目标像素。变异（cx1 少一源列）在六种形状上打印 "presented 7x1024 does not cover needed 8x1024"。
- [x] 首版覆盖测试是假绿：用参考帧预填充目标，掩盖了覆盖不足；改为哨兵填充 + 独立覆盖规则后才捕获变异。
- [x] C0 0/0；ctest 116/116；rtsc_view_tests 8025 checks。
- [ ] 未验证：真机撕裂（需可达 Windows RDP 主机）。

## batch955（2026-11-08，多显示器光标丢失）
- [x] 缺陷：RenderMonitorTo 把远控光标画进整个显示器目标，而上报的 dst_dirty 只合并 memcpy 带与映射合成区。光标落在两者之外时，箭头被写入缓冲却永不上传——光标消失，且上一帧的旧箭头留在屏幕上。该函数自己的注释已承诺 dst_dirty 必须覆盖本次绘制的全部像素。
- [x] 修复：DrawCursor 增加可选 out 矩形（记录实际写到的、与 clip 相交的范围，缓存指针与回退箭头两个分支都写），RenderMonitorTo 把它并进 dst_dirty。RenderTo 原本已把光标裁到上报矩形，行为不变。
- [x] 红证：view_monitor_render_reports_every_pixel_it_paints 报 49 像素画在报告矩形 {20,20 40x20} 之外，首个在 (40,40)。绿证 8034 checks 0 fail。变异（从并集中删掉 cursor_rect）→ 同样 49 像素变红。
- [x] 另补 view_accumulated_partial_repaints_match_one_full_render（cy1 少一行的变异下 5 种形状各 185–7680 像素变红），覆盖上一轮说的“跨帧”遗留项。
- [x] C0 0/0；ctest 116/116。
- [ ] 未验证：真机撕裂（需可达 Windows RDP 主机）。

## batch957（2026-11-08，单窗口光标裁剪）
- [x] RenderTo 已把光标裁剪到 present_out 上报矩形（第 2546 行 DrawCursor(dst, vt, presented)），方向本就正确；但没有任何测试锁定它，而同型的 RenderMonitorTo 刚在 batch955 修过同类缺陷，两条兄弟路径可能再次漂移。
- [x] 新增 view_single_window_render_paints_only_inside_the_reported_rect：三种几何 × 三种脏矩形（光标在矩形内、在矩形外、整帧），断言上报矩形外无任何像素偏离哨兵值。
- [x] 变异：把 DrawCursor 的 clip 换成整个视口 → 三种几何各 104 像素画在上报矩形之外，首个 (640,512)。恢复后 8046 checks 全绿。
- [x] C0 0/0；ctest 116/116。
- [ ] 未验证：真机撕裂（需可达 Windows RDP 主机）。

## batch959（2026-11-08，缩小视图的脏区映射漏像素 = 拖动残影）

- [x] 根因：RenderTo 把源脏矩形映射到目标时，四条边界一律用 FirstDestShowingSource（放大轴的中心采样逆规则）。但采样规则按轴按方向变化：缩小轴用覆盖平均（resample.cpp BuildAxis，目标 d 覆盖 [d*S/D, ((d+1)*S-1)/D]），放大轴用双线性双抽头（make_tap）。缩小时 1px 宽的脏列落在两个中心采样之间，算出 cx0==cx1 直接 return，既不写 present_out 也不上传该列 —— 屏幕保留上一帧。放大时目标 4 会以 24/32 权重读取源像素 2，旧映射也漏掉它。
- [x] 另一处：提前返回时不写 present_out，调用方拿着“源坐标”的矩形去 PresentRect，等于向未绘制的区域呈现。
- [x] 修复：新增 detail::DestShowingSourceRange(v, S, D, AxisRule, &first,&last)，按 kIdentity/kCoverage/kNearest/kBilinear 四种规则逐轴求包含该源像素的目标区间；RenderTo 用 ChooseResample + 逐轴是否缩小选规则，并用区间两端求脏矩形的四边；空结果显式写 present_out = 空。
- [x] 红证：view_downscaled_dirty_rect_covers_every_destination_pixel_it_changes，7 个几何 × 脏矩形，判据是“改变前后整帧差分的每个目标像素都必须在呈现矩形内且等于新值”。修复前 0.5x 漏 50 像素、非整数 80→32 漏 64、1.5x 放大漏 300。
- [x] 变异 3 组：起始边换回 kNearest（50/32/150 漏报）、结束边换回 kNearest（32/150 漏报）、覆盖率上界 v 改 v+1 写成 v（单测 100→50 时 last 全体偏一）。三组全红，恢复后绿。
- [x] 修正旧断言 GraphicsPipeline 2x 的 present.right/bottom 4 → 5：双线性下目标 4 确有 24/32 权重来自源像素 2；补 (4,4) 已重绘 / (5,5) 仍是哨兵两个像素探针作为数字的依据，避免只改常量。
- [x] 新单测 graphics_detail_dest_range_matches_each_sampling_rule：对每种规则逐点暴力校验“区间内每个目标都覆盖 v、区间外都不覆盖”，并断言 80→32 确实存在被两个目标共享的源像素（这正是被漏掉的那类）。
- [x] 顺带定位此前两次“未复现的 ctest 失败”真身：fit_frame_under_16_7ms 是墙钟预算断言，ctest -j 8 并发时中位数 18–25ms、单独跑 3.2–6.5ms。已给 graphics 加 set_tests_properties(RUN_SERIAL TRUE)，之后 3 次 -j 8 全绿。此前把它记成“未复现”，现在有了机制性解释。
- [x] C0 0 error / 0 warning；ctest 116/116（-j 8 连续 3 次）；graphics 177 tests/7233 checks；view 85 tests/8067 checks。
- [ ] 未验证：真实 RDP 主机上拖动窗口的肉眼观感（需可达 Windows RDP 凭据）。

## batch960（2026-11-08，连接栏每次鼠标移动都整条重绘）

- [x] 缺陷：window_win32.cpp 的 WM_MOUSEMOVE 在连接栏可见时无条件 InvalidateBar()。指针只要不在栏上（例如在远程画面里拖动窗口），每次移动都让整条栏（实测 {0,0 2048x24}）重新失效并重绘。拖动远程窗口时鼠标移动按输入速率到达，条带每秒被重填几十次，叠在拖动自身的更新上——正是用户报告的闪烁来源之一。同一按钮内部移动也重绘，属纯浪费。
- [x] 修复：只在悬停按钮真正变化时 InvalidateBar（进入不同按钮、从按钮移出到栏空白、离开栏进入画面各重绘一次）；栏内同按钮移动与画面内移动不再重绘。bar_hover_button_ 的清除与重绘解耦：只有从非 kNone 变为 kNone 才重绘，避免已隐藏的栏在指针移动时反复失效。
- [x] 红证：window_win32_bar_repaints_only_when_the_hovered_button_changes。用 SendMessageW 同步派发（PollEvent 会泵 WM_PAINT 清空更新区，导致看不到失效），再用 GetUpdateRect 判断是否请求重绘。修复前 "strip repainted for a move to (100,120): {0,0 2048x24}" 与 "strip repainted while staying on one button" 两处失败。
- [x] 变异 2 组：① 悬停判断加 `|| true` → 仅"同一按钮内移动"变红；② 追加无条件 InvalidateBar → "画面内移动"变红。两组各自命中不同断言，说明断言不是同一条判据的重复。
- [x] 绿证：rtsc_ui_tests 146 tests / 867 checks / 0 fail；C0 0 error / 0 warning；ctest 116/116（-j 8）。
- [ ] 未验证：真机拖动时闪烁的肉眼观感（需可达 Windows RDP 凭据）。

## batch961（2026-11-08，假绿测试撤除）

- [x] 假设：Resize 放大后 RecreateBitmap 只拷贝重叠区，新区域保留 CreateDIBSection 未初始化内存，而 dib_is_current_=true 使 WM_PAINT 直接 blit。写守护测试 win32_resize_growth_publishes_the_surface_for_the_new_region。
- [x] 变异 1（poison 整个新 DIB 为 0x5A）：变红（overlap 与 grown 都报 90,90,90）。
- [x] 变异 2（只让放大的零填充分支失效）：**仍绿**。原因：本机 CreateDIBSection 返回零页，"新区域全零"与"未初始化"在屏幕上无法区分 —— 断言被分配器的偶然行为满足，是假绿。
- [x] 处理：测试已**撤除**（不作为守护），不保留无法被变异击穿的断言。产品代码未改：两轮变异都没能证明存在真实缺陷，凭推测改代码违反第 6 条。
- [x] 教训：断言内存"未初始化"语义时，必须先把被测缓冲区写成产品不会产生的值，再要求产品覆盖它；禁止依赖分配器行为。已写入 discover/memory。
- [x] 证据：ui 146 tests / 867 checks / 0 fail；C0 0 error / 0 warning；无残留变异（检索 MUTATION-PROBE / else if (false) 为空）。
- [ ] 仍开放：真机拖动观感；"功能不完善"具体项（需用户指名）。

## batch962（2026-11-08，D2D presenter 的 resize 失败状态不一致）

- [x] 缺陷：D2dPresenter::Resize 在 CreateBitmap 失败时先释放旧 bitmap_，再 return false，但不清 target_、不复位 width_/height_。此时 ready()（target_ != nullptr）谎报可用，而 Upload() 因 bitmap_ 为空恒失败；调用方 window_win32.cpp:327 只检查返回值却未使用，presenter 卡在"有目标无位图"的不一致态，后续每帧静默失败 —— 屏幕上表现为画面卡住或撕裂。
- [x] 修复：失败分支调用 ReleaseDeviceResources()（清 target_/bitmap_/has_frame_/needs_full_upload_）并把 width_/height_ 归零，使 ready() 与 Upload() 一致；调用方下一帧 Present 返回 false 即回退 GDI。
- [x] 红证/绿证：新增 win32_d2d_resize_failure_drops_the_device_resources（源码契约：失败分支必须含 ReleaseDeviceResources）。变异（删掉该调用）→ FAIL at test_d2d_render_path.cpp:122；恢复后 10 tests/93 checks 全绿。
- [x] 顺带修真 C11 矛盾：window_win32_d2d.h 的 needs_full_upload_ 注释称"由 Initialize/Resize/Compose 设置"，实际只有 CreateDeviceResources/Resize/Upload 写入，Compose 从不写（语义上也不该写：它只换覆盖层）。改为列出真实写入点并说明 Compose 不参与。
- [x] 证伪（本轮未改代码）：① TILE_UPGRADE 三分量共用同一组 BitPos，合法性检查相同，"部分更新残留"不可达；② render_band_count_for_test_ 是 static 但生产恒 0，无并发写风险；③ 分带并行与单线程等价性已有 banded_scaling_is_bit_identical_to_single_thread 覆盖。
- [x] C0 0 error / 0 warning；ctest 116/116（-j 8）；d2d 10 tests/93 checks。
- [ ] 未验证：真机撕裂与拖动观感（需可达 Windows RDP 主机）。

## batch963（2026-11-08，连接栏揭示时不请求重绘 —— batch960 引入的回归）

- [x] 缺陷：WM_MOUSEMOVE 先调用 `bar_.OnMouseMove`（y < reveal_zone → `Show()` 置 visible_），随后失效判定只比较悬停按钮。指针进入顶部揭示区且在空白栏上时 `hovered == kNone == bar_hover_button_`，于是栏已可见却不请求重绘；[READ: src/ui/window_win32.cpp:816-845; src/ui/connection_bar.cpp:35-46]。batch960 之前该分支是无条件 InvalidateBar，所以是 batch960 的优化引入的回归：空闲会话（无远程更新触发帧）里栏看不见，直到某个无关帧变化才出现。
- [x] 修复：在 `OnMouseMove` 前后记录可见性，`!bar_was_visible && bar_.visible()` 时清除悬停并 `InvalidateBar()`；不改变 batch960 的"仅悬停变化才重绘"契约。
- [x] 红证：`window_win32_bar_repaints_when_the_top_edge_reveals_it`，修复前 "bar revealed without requesting a repaint" + 3 checks FAIL（4516/4521/4522）。
- [x] 修复后绿：实测失效矩形 `{0,0 2048x24}`（整条栏、从左上起、覆盖满宽），147 tests/876 checks/0 fail；batch960 的 `window_win32_bar_repaints_only_when_the_hovered_button_changes` 同时保持绿。
- [x] 变异：删掉揭示分支的 `InvalidateBar()` → 同一测试 3 checks 变红；恢复后全绿。
- [x] 测试自身缺陷已纠正：初版在 `SetFullscreen(true)` 之前读 surface 宽度（320），而全屏会 resize 到显示器宽度，正确的 `{0,0 2048x24}` 被判成 FAIL。宽度改为全屏后读取（4521 的 want 2048）。
- [x] C0 0 error / 0 warning；ctest 116/116（-j 8）。
- [ ] 未验证：真机全屏下栏出现的肉眼观感（窗口级截图受禁令限制，且需可达 Windows RDP 主机）。

## batch964（2026-11-08，光标形状变化导致整屏重绘 —— 拖动卡顿的直接来源）

- [x] 缺陷：光标形状变化的四条路径（kPtrDefault / kColorPointer+kPointer / kCachedPointer / kLargePointer / kPtrNull）都设 `coarse_dirty = true`（整屏标脏）；而光标**位置**变化早已是精确小矩形 [READ: src/client/graphics.cpp:419-425, 448-472, 478-495, 497-514, 516-524]。拖动远程窗口时光标在箭头/调整大小/文本 I 型之间每秒切换多次，每次形状变化都强制整帧 rescale + RGBA→BGRA，fit/缩小视图下这是整屏重采样——正是用户报告的卡顿/撕裂加剧源。
- [x] 修复：新增 `MarkPointerSpriteDirty()`（按 pointer−origin−hotspot 与当前精灵尺寸标脏，隐藏态不标），四条形状路径改为"标旧框 → 换状态 → 标新框"。
- [x] 红证：`graphics_pointer_shape_change_dirties_only_the_cursor_box`，修复前 "shape change dirty: 2073600 px over 1 rects, box {0,0 1920x1080}"，2 checks FAIL。
- [x] 绿证：修复后 "shape change dirty: 4 px over 1 rects, box {900,600 2x2}"，178 tests / 7240 checks / 0 fail。
- [x] 变异：删掉形状更新后的 `MarkPointerSpriteDirty()` → 该测试 2 checks 变红（`!rects.empty()` 与 `covers_new`）；恢复后全绿。
- [x] 变异轮次的一个观察（已排除）：同一轮 `fit_frame_under_16_7ms` 也报红，但那轮机器被并发占用；恢复后重跑实测 4.55/6.96/4.34/3.36 ms（限 16.7），不是产品缺陷。
- [x] 顺带修正我自己引入的两处编辑事故：一次误删 `MarkSurfaceRectDirty` 的 `w <= 0 || h <= 0` 守卫、一次把换行并进注释行；两处都在提交前被读回发现并原样恢复，最终 diff 仅含实际改动。
- [x] C0 0 error / 0 warning（全量 ninja）；ctest 116/116（-j 8）。
- [ ] 未验证：真机拖动时的肉眼观感（需可达 Windows RDP 主机）；光标精灵框与实际绘制热点在非 1:1 缩放下的对应关系沿用 DrawCursor 的既有规则，未新增测试。

## batch965（2026-11-08，宽扁脏区并行反而更慢 —— 每次拖动工具栏/滚动带的效率倒退）

- [x] 实测（临时探针 `batch965_measure_band_cost`，跑完已撤除）：1920×40 工具栏条带串行 0.83 ms、自动并行 1.51 ms；1520×40 滚动带串行 0.66 ms、自动并行 1.29 ms。全屏 1920×1080 则并行 4.94 ms vs 串行 21.93 ms（并行确实该用于大区域）。
- [x] 根因：`bands` 先按 hardware_concurrency(32)→16，再只按行数夹取：40 行的脏区允许 40 个线程，每个只做 1 行；线程创建与 join 的开销完全盖过重采样本身。窄而高的区域不受影响，所以既有 `fit_frame_under_16_7ms` 从未暴露它。
- [x] 修复：新增 `kMinRowsPerBand = 16`，`bands = min(bands, rows/16)`，不足 16 行直接走串行（src/client/graphics.cpp:2654-2673）。
- [x] 红证：`graphics_auto_banding_does_not_lose_to_serial_on_a_wide_short_band`，修复前 ratio 1.67（auto 1.686 ms vs serial 0.857 ms），1 check FAIL。
- [x] 绿证：ratio 0.81–0.83（auto 0.65–0.68 ms vs serial 0.79–0.86 ms）；graphics 179 tests / 7242 checks / 0 fail。
- [x] 变异：`kMinRowsPerBand` 16 → 1 → 同一断言变红（ratio 1.69）；恢复后绿。
- [x] 断言的边界说明（W5）：这是墙钟方向性断言（同机内 auto ≤ 1.6×serial，取两轮中各自最小值），不是精确预算；机器需 ≥8 逻辑核，不足则跳过。`graphics` 套件已有 `RUN_SERIAL TRUE`，不会在 -j 8 下被邻居抬高。
- [x] C0 全量 0 error / 0 warning；ctest 116/116。
- [ ] 未验证：真机拖动观感（需可达 Windows RDP 主机）。

## batch966（2026-11-08，PresentRect 用 DIB 宽度当源行距 —— 缩放后画面错位/越界读）

- [x] 缺陷：`PresentRect` 的 GDI 转换把 `dib_w` 同时用作目标与**源**行距（[READ: src/ui/window_win32.cpp:512 修复前]），而 `surface_` 的宽度与之不同时（`Resize` 先改 surface_，`RecreateBitmap` 失败则 DIB 保持旧尺寸），每一源行都从错误偏移读取：变大时按旧窄行距读（行错位），变小时越界读。
- [x] 同型对照：`ConvertWholeSurfaceToDib` 一直正确区分 `row_bytes`（DIB）与 `src_row`（surface）（src/ui/window_win32.cpp:1696-1701）—— 只有 `PresentRect` 一处混用。
- [x] 修复：拆成 `dst_row_bytes`（dib_w）与 `src_row_bytes`（surface_.width()）。
- [x] 红证/绿证：`win32_present_rect_uses_the_surface_pitch_for_the_source_rows`，解析 RgbaToBgra 的实际实参；变异（src_row_bytes 改回 dib_w）→ 2 checks 红；恢复后 148 tests/890 checks/0 fail。
- [x] 顺带修掉一处**既有间歇失败**（1/6 概率）：`window_win32_connection_bar_restore_exits_fullscreen` 用 PostMessageW + PollEvent，消息投递顺序不受控，偶发 `ev.kind == kNone`。改为 SendMessageW 同步派发；连跑 10 次全绿。
- [x] 测试自身缺陷（我引入并纠正）：首版用 `find(')')` 找实参结尾，被 `static_cast<uint8_t*>(...)` 的右括号截断，comma 解析失败；改为完整括号配对。
- [x] C0 全量 0 error / 0 warning；ctest 116/116（-j 8）。
- [ ] 未验证：`RecreateBitmap` 失败后继续 PresentRect 的真实路径（当前无注入手段），断言锁定的是源码契约（源行距来自 surface_.width()），不是端到端行为。
## batch967（2026-11-08，连接栏 overlay 吞掉已转发的拖动，远端窗口粘住光标）

- [x] 缺陷：全屏连接栏把落在 24px 栏带内的鼠标消息**无条件 `return true`** 吞掉——包括本窗口**已经转发给远端的按下**所对应的移动与释放。[READ: src/ui/window_win32.cpp:847-851, 889-916 修复前]。在栏带处拖动即冻结（move 被吞），松手被吞则远端只见过 down、永远等不到 up，远端窗口粘在指针上跟着走——正是用户报告的"拖动里面的窗口"异常。
- [x] 半边证据：move 路径与 button 路径**各自独立**吞消息（两处 `return true`），只改一处仍会漏。这就是两条断言的来源。
- [x] 修复：① move 仅在 `held_buttons_ == 0` 时才把指针当栏内悬停处理；② 释放仅当该按钮**未被本窗口转发过**（`(held_buttons_ & bit) == 0`）才归栏，否则照常转发。按下仍归栏（栏是自己的 chrome）。顺带把重复的 button/down 计算提到分支之前复用（C6 禁止重复知识）。
- [x] 红证：`window_win32_bar_does_not_swallow_a_forwarded_drag`。变异 1（恢复 move 无条件吞）→ "move over the strip was swallowed"，3 断言红；变异 2（让 `release_of_forwarded` 恒 false）→ "release over the strip was swallowed"，另 3 断言红。两组命中**不同**断言，说明两条判据不是同一条的重复。
- [x] 绿证：恢复后 ui 149 tests / 906 checks / 0 fail；C0 全量 0 error / 0 warning；ctest 116/116。
- [ ] 未验证：真机全屏拖动时远端窗口是否确实跟随（需可达 Windows RDP 主机，凭据仍受阻于 docs/real-server-investigation.md）。
## batch968（2026-11-08，指针静止在连接栏上时，栏仍按计时器消失）

- [x] 缺陷：`OnMouseMove` 是**唯一**刷新 `last_activity_` 的路径 [READ: src/ui/connection_bar.cpp:35-46]，而指针停在栏上不动就不再产生 `WM_MOUSEMOVE`；`Tick` 到期即 `visible_ = false` [READ: src/ui/connection_bar.cpp:52-58 修复前]。于是用户把指针停在按钮上瞄准，3 秒后栏从**指针底下**消失。头文件契约明写"hovering the bar itself counts as activity" [READ: include/rtsc/ui/connection_bar.h:58-60]，实现与契约矛盾。
- [x] 修复：`Tick` 改为接收指针坐标与窗口宽度，指针位于栏带内即刷新 `last_activity_` 并直接返回；不在栏内才走计时判定。坐标与宽度是**参数**而非记忆状态——调用方（`PollEvent` 的 tick 循环）本来就知道指针在哪。
- [x] 连带必须处理的回归（我引入后自查发现）：`last_mouse_x_/y_` 初值都是 0，而 (0,0) 落在栏带内，于是**指针从未进入**的窗口会被永久判为"停在栏上"，栏再也不隐藏。新增 `have_mouse_pos_`，未收到过鼠标消息时传 (-1,-1)。[READ: src/ui/window_win32.cpp:1804-1813, 562-564]
- [x] 红证：`connection_bar_a_resting_pointer_keeps_the_bar_up`。修复前实测 `bar hid under a resting pointer after 4 s (height=24)`，3 条断言 FAIL。首版红证本身写错（`OnMouseMove(60, height/2)` 未进入 reveal_zone=8，栏根本没显示），改正为先 `(60,2)` 揭示再停靠。
- [x] 变异 3 组，组组命中：① 删 `last_activity_ = now` → 1 断言红；② `pointer_y < config_.height * 0` → `hover_inside_the_bar_counts_as_activity` 与 `resting_pointer` **两个测试**共 3 断言红。
- [x] 变异 **2 次因 /WX 编译失败**（`if (false && ...)` 触发 C4127、删宽度判断触发 C4100 未使用参数）——这类变异无效，不算击穿，已换掉并如实记录。
- [x] 既有断言按新契约校正两处：`connection_bar_reveals_at_the_top_edge_and_auto_hides` 的隐藏时点改为 `3001 + bar.height()`（计时从指针离开栏那一刻起算）；`hover_inside_the_bar_counts_as_activity` 补上"仍在栏上超时也不隐藏"与新时点。
- [x] 绿证：ui 150 tests / 911 checks / 0 fail；C0 全量 0 error / 0 warning；ctest 116/116。
- [ ] 未验证：真机全屏下把指针停在栏按钮上的肉眼观感（需可达 Windows RDP 主机）。
## batch969（2026-11-08，RenderTo 两处提前返回不写 present_out）

- [x] 缺陷：`RenderTo` 有一点七种"什么都没画"的出口，只有 `cx0 >= cx1` 那条写了空 `present_out`（并附注释说明这是缺陷）。另两处提前返回**不写**——空 `dst`（[READ: src/client/graphics.cpp:2539 修复前]）与退化 transform（[READ: 2542-2544 修复前]）。调用方从"传入的源坐标矩形"起步，于是把**源矩形当作目标矩形**呈现：缩放视图下数值错位，空 surface 下更是无意义。
- [x] 同型证据：2603 处已有正确写法 + 注释 "`leaving present_out untouched` made it present the SOURCE rectangle it had passed in, i.e. a destination rectangle nothing had painted"——说明这一语义早被识别，只是没覆盖全部出口。
- [x] 修复：两处提前返回补 `*present_out = Rect{}`（判空保护），并把"每个不绘制的出口都必须报告"写成首段注释，避免下一次再漏。
- [x] 红证：`view_render_reports_nothing_on_every_early_exit`。修复前实测 `empty destination: RenderTo painted nothing but reported {320,256 320x256} as presented`，1 断言 FAIL。
- [x] 变异 2 组各自命中不同出口：删空 dst 分支的写入 → 报 `{320,256 320x256}`；删退化 transform 分支的写入 → 报 `{10,10 90x90}`。
- [x] **我的测试两次假绿，均已纠正**（详见 discover）：① `Rect` 是 `{left,top,right,bottom}` 半开区间，我按 `{x,y,w,h}` 理解；② 首版用源尺寸推导预置矩形，空源用例塌成空矩形，断言平凡为真——变异 2 首轮因此**未击穿**，我判定为假绿重写。
- [x] 绿证：view 86 tests / 8071 checks / 0 fail；C0 全量 0 error / 0 warning；ctest 116/116。
- [ ] 未验证：真实 RDP 会话中该路径的实际触发（空 dst 与退化 transform 都属于边界态，生产 GUI 正常时不会进入）。
## batch970（2026-11-08，远端光标隐藏时本地光标也被清空 —— 客户区完全没有光标）

- [x] 缺陷：`WM_SETCURSOR` 在 `HTCLIENT` 且不在连接栏上时**无条件** `SetCursor(nullptr)` [READ: src/ui/window_win32.cpp:685 修复前]，完全不问远端是否真在绘制光标。微软文档（SetCursor）明确："If this parameter is NULL, the cursor is removed from the screen"。因此当服务器发 `TS_PTR_NULL_ATTR`（隐藏光标）或**尚未发送任何指针形状**时，客户区里没有任何光标——用户看到的是一个"点不动、像死了"的界面。
- [x] 缺口证据：`GraphicsPipeline` 早已提供 `cursor_visible()` [READ: include/rtsc/client/graphics.h:418] 与 `has_pointer()` [READ: :310]，但两者在**生产代码中零调用**（BASH: grep 无命中）——管线知道自己在画什么，窗口层却从不询问。纯函数 `HideLocalCursorForHit` 的签名只有 `(hit_code, over_connection_bar)` [READ: src/ui/win32_frame_theme.h:24 修复前]，结构上无法表达该状态。
- [x] 可达性：合成服务端 `tools/rtsc_server` 从不发送指针更新（BASH: 该目录下无 `kPtrPosition`/`kPtrDefault`），所以任何用它建立的会话都会落在"远端无光标 + 本地被清空"的状态。真实服务器在会话初期或全屏视频/文字输入场景同样会隐藏光标。
- [x] 修复：`HideLocalCursorForHit` 增第三参 `remote_cursor_drawn`；`Window::SetRemoteCursorDrawn` 新虚函数（默认 no-op，保持 X11/Wayland/headless 不变）；Win32 后端存 `remote_cursor_drawn_`（初值 true——不画自己指针的后端必须保留系统箭头）；GUI 在每帧呈现前把 `cursor_visible()` 推给**所有**窗口（/multimon 下每个窗口都有同一问题）。
- [x] 红证：`win32_theme_keeps_the_local_cursor_when_the_remote_one_is_hidden`（策略）与 `win32_remote_cursor_state_is_wired_from_the_pipeline`（接线）。第二条锁住"值必须来自 cursor_visible() 而非常量"，避免修复退化成硬编码。
- [x] 变异 2 组各命中不同断言：`(remote_cursor_drawn || true)` → 策略断言红；把推入值改成 `true` 常量 → 接线断言红。
- [x] 变异无效记录：直接删掉 `&& remote_cursor_drawn` 在 /WX 下触发 C4100（未使用参数）编译失败，跑的是旧二进制，不算击穿，已换写法。
- [x] 绿证：ui 152 tests / 918 checks / 0 fail；C0 全量 0 error / 0 warning；ctest 116/116。
- [ ] 未验证：真机上"远端隐藏光标时本地显示系统箭头"的观感；以及真实服务器发送 TS_PTR_NULL_ATTR 的时序（合成服务端根本不发指针，无法覆盖该时序）。
## batch971（2026-11-08，缩放回到 1:1 时清掉 dragging，导致幽灵释放被转发给远端）

- [x] 缺陷：`zoom > 1` 时左键按下被视图**消费**并置 `dragging` [READ: src/client/view.cpp:292-307]；滚轮缩回 `zoom <= 1` 时把 `dragging` 重置为 false [READ: 修复前 365/394/406/422/430/438 共 6 处]；松手时 `!dragging` → `return false` → **转发给远端**。远端因此收到一个**从未有过对应按下的释放**，打乱其按钮状态并取消用户那边正在进行的拖动。属第 17 条"幽灵响应"。
- [x] 同型排查：全函数 7 处 `state.dragging = false`，只有 L300（释放分支）是合法清除点，其余 6 处都是模式/缩放切换，全部删除。删除后 `dragging` 的语义单一化：**只由结束它的那次释放清除**。
- [x] 修复：删 6 处，并在唯一的释放点加注释说明"只由释放关闭手势；若在此之外的缩放/适应分支清除，最终释放会被当成新点击转发"。
- [x] 红证：`zoom_pan_gesture_release_is_always_consumed_after_its_press`。修复前实测 `the release of a consumed pan press was forwarded to the remote (zoom now 1.00, dragging=0)`，1 断言 FAIL。测试同时覆盖对称性：第二次释放（手势已关闭）必须**不**被吞；1:1 下的按下/释放都不属于视图。
- [x] 变异 2 组各命中不同断言：把 `dragging = false` 加回滚轮分支 → 精确复现原缺陷（1 红）；把释放改成无条件 `return true` → 我的 2 条 + 既有 `zoom_drag_and_wheel_pan_the_view` 共 3 红。
- [x] 绿证：view 87 tests / 8078 checks / 0 fail；C0 全量 0 error / 0 warning；ctest 116/116。
- [x] 本轮排除（非缺陷）：标题冗余前缀 `host:port - RTSC - zoom 100%` 已被既有断言锁定为契约，属设计选择不改；`PumpAudioInput` 已有早退守卫；`EndFrame` 失败路径完整。
- [x] 环境限制：GUI 需要在交互桌面才能跑，本环境无法做端到端拖动测量（`rtsc_gui.exe` 直连合成服务端会挂起、需强杀）。真机观感仍未验证。

## batch972（2026-11-08）连接栏吞下按下却不吞释放 —— 幽灵释放（batch971 同型）

- 缺陷：`WM_LBUTTONDOWN` 落在全屏连接栏上时，栏执行自己的动作后 `return true` 吞掉，但**既不记入 `held_buttons_` 也不 `SetCapture`** [READ: src/ui/window_win32.cpp:928-975 修复前]。于是"按下栏按钮 → 滑出栏外 → 在远端画面里松手"这条路径，释放走转发分支，远端收到**没有对应按下的释放**（第 17 条幽灵响应）。
- 与 batch971 完全同型：视图层 `dragging` 被误清导致释放逃逸；这里是**输入路由层**缺少"谁吞了按下就由谁吞掉整段手势"的记账。同一类缺陷在两个层次各出现一次。
- 同型排查（C9）：`WM_MOUSEMOVE` 分支同样只按坐标判定（`my < bar_.height()`），按住栏上的按钮拖出栏外后，移动会被转发，远端指针被本地 chrome 的操作带跑。
- 修复：新增 `bar_held_buttons_` 掩码，与 `held_buttons_` 并列但语义不同——`held_buttons_` = 远端已见过按下、必须收到释放；`bar_held_buttons_` = 远端从未见过按下、释放绝不能转发。按下时置位并 `SetCapture`；移动路径 `bar_held_buttons_ != 0` 直接消费；释放路径优先判定并清位；`ReleaseHeldButtons` 清位但**不合成 up**（否则又是幽灵释放）。
- 红证：`window_win32_bar_press_is_released_even_when_the_pointer_leaves_it`；修复前实测 `the release of a consumed bar press was forwarded to the remote (kind=3 down=0 at (10,200))`，2 断言 FAIL。
- 测试双侧守护：手势结束后画面里的新按下必须正常转发（防止"吞掉所有释放"的过度修正）。
- 变异 2 组：`release_of_bar_press = false` → 精确复现原缺陷（1 红）；移动路径不消费 → `move after a consumed bar press forwarded as kind=2`（1 红）。
- 变异失败记录：首次用 `(release_of_bar_press || true)` 恒真短路，逻辑上等价于原代码而非变异；`if (cond && false)` 会触发 C4127 在 /WX 下编译失败（跑的是旧二进制）。均改用不触发警告的等价改写后重做。
- 验证：ui 153 tests / 927 checks / 0 fail；C0 全量 0 error / 0 warning；ctest 116/116（28.33s）。
- 未验证：真机上"按栏按钮后滑出松手"的观感（需 Windows RDP 主机）。

## batch973（2026-11-08）指针离开窗口后连接栏永不自动隐藏 —— 陈旧坐标当活动

- 缺陷：窗口从不调用 `TrackMouseEvent(TME_LEAVE)`，也没有 `WM_MOUSELEAVE` 分支 [BASH: grep 无匹配]；`last_mouse_x_/y_` 只在 MouseMove/Button/Wheel 里更新 [READ: src/ui/window_win32.cpp:848-...]。
- 后果：指针**从顶边**离开窗口（正是揭示连接栏的那条手势）后，记住的坐标永远停在条内（y<24）；`Tick` 因此每轮都判定"指针停在栏上"并刷新 `last_activity_` [READ: src/ui/connection_bar.cpp:52-62]，自动隐藏永不触发，深色条常驻遮住远端画面顶部 —— 直接对应"画面被挡住/又丑"的抱怨。
- 同型：`bar_hover_button_` 同样不会被清除，按钮高亮在无指针时残留（batch963 的收窄条件只在"值变化"时重绘，残留状态永远等不到变化）。
- 修复：MouseMove 每次重新武装 `TRACKMOUSEEVENT{TME_LEAVE}`（请求被一次 leave 消费）；新增 `WM_MOUSELEAVE` 分支清 `have_mouse_pos_` 与 `bar_hover_button_`，高亮存在时 `InvalidateBar()`。
- 红证：`window_win32_reports_the_pointer_leaving_the_window`；修复前 5 断言 FAIL（无 leave 臂、无 have_mouse_pos_ 清除、无 TrackMouseEvent、无 TME_LEAVE、无重绘）。
- 变异 3 组，各命中不同断言：删 `have_mouse_pos_ = false`（文本断言）；`dwFlags = 0`（TME_LEAVE 断言）；删 `InvalidateBar()`（**行为**断言 `leave_repaint`，证明它不依赖文本匹配）。
- 测试不依赖 DPI：按钮位置改为从右边缘向左扫描，命中第一个触发重绘的槽位，而非假设 (310,5)。
- 验证：ui 154 tests / 934 checks / 0 fail；C0 全量 0 error / 0 warning；ctest 116/116。
- 未验证：真机上"指针从顶边移出后连接栏 3 秒自动隐藏"的观感（需 Windows RDP 主机）。

## batch974（2026-11-08）/multimon 下共享"上次视口尺寸"每轮翻转 —— 空闲也满帧重绘

- 缺陷：渲染循环只保留**一对** `last_view_w/h`，遍历每个窗口逐个比较 [READ: tools/rtsc_gui/main.cpp:4308-4315 修复前]。单窗口时正确；`/multimon` 下每个窗口是一块尺寸不同的显示器，这对值被窗口 0 覆盖后再与窗口 1 比较必然不等，下一轮反向亦然。
- 后果：`view_dirty` **每轮都为真** → 每帧走全源重绘路径（重采样整个虚拟桌面 + 全量上传），即使会话完全静止。这正是"UI 性能差 / 画面持续闪烁"的直接来源之一；同时 DISP 通道拿到的是最后被遍历那个窗口的宽度。
- 修复：抽出 `rtsc::gui::ViewSizeTracker`（每窗口各自记住尺寸），前端改为 `view_sizes.Observe(wi, w, h)`；DISP 用 `last_width(0)/last_height(0)`（通道只为窗口 0 打开）；`/multimon` 重建窗口后 `Reset()`（否则新窗口继承旧尺寸被判"未变化"而永不绘制）。
- 红证：`gui_render_loop_tracks_view_size_per_window`；修复前 6 断言 FAIL（无 include、无 tracker、无 Observe、无 Reset、`last_view_w/h` 仍存在）。
- 变异 2 组：所有索引都写 `sizes_[0]`（单槽退化）→ **spurious 从 0 变 16**，7 断言红，精确复现"每轮误报"；`Reset()` 空实现 → 2 断言红。
- 变异失败记录：首次变异删掉 `index` 使用触发 C4100，/WX 下编译失败，跑的是旧二进制（看似全绿）；改为仍使用 `index` 的写法后重做。
- 陷阱复现：`Copy-Item` 恢复后 mtime 未变，ninja 跳过重编，测试仍红；必须重置 `LastWriteTime` 后重编（本会话第 2 次踩到）。
- 编辑事故：一次 `edit` 把 CMakeLists.txt 的注释与 `add_executable` 拼到同一行，导致 CMake 解析失败；已修复并重新 configure 验证。
- 验证：view_size_tracker 3 tests / 24 checks / 0 fail；ui 154/934/0；C0 全量 0 error / 0 warning；ctest 117/117（新增该套件）。
- 未验证：真机 `/multimon` 下空闲 CPU 占用与帧率的实际改善（需多显示器 + Windows RDP 主机）。

## batch975（2026-11-08）连接栏 5 个字形中 3 个在所用字体里不存在 —— 画成豆腐块

- 缺陷：`PaintConnectionBar` 用 `Microsoft YaHei UI` 画 `U+25C9`(固定图钉)、`U+21F1`(还原)、`U+2715`(关闭) [READ: src/ui/window_win32.cpp 修复前 paint_button 四行]。
- 实测证据（本机，真实 GDI，`GetGlyphIndicesW` + `GGI_MARK_NONEXISTING_GLYPHS`）：这三个码点均返回 **65535 MISSING**；对照 `U+25CB`/`U+2013` 为 ok。GDI 对缺失码点画**空方框（tofu）**，即 4 个按钮里 3 个是不可辨识的空白方块 —— 正面命中"又丑又难看"。
- 候选实测：`U+25CF`(●) ok、`U+2199`(↙) ok、`U+00D7`(×) ok；`U+25FE`/`U+2716`/`U+2717`/`U+2573` 中只有 `U+2573` ok。
- 修复：字形抽到 `src/ui/connection_bar_glyphs.h` 的 `kBarGlyph*` 常量（全部实测存在），`window_win32.cpp` 改为引用常量，删除三个缺失码点。
- 为什么要抽头文件：测试必须拿**同一份**常量去问**真实 GDI 字体**；写在 paint 内联字符串里，测试只能做文本匹配，无法证明"这个字体有没有这个字"。
- 红证 1：`connection_bar_glyphs_exist_in_the_bar_font`（真字体查询，修复前未接线时用旧码点会 MISSING）。
- 红证 2：`connection_bar_paints_the_verified_glyphs`；接线前 9 断言 FAIL（5 个常量未使用 + 3 个缺失码点仍在）。
- 变异 2 组：把 `kBarGlyphPinOn` 改回 `U+25C9` → 字体查询红（打印 "U+25C9 is MISSING"）；把 close 改回 `L"\u2715"` → 接线测试红（2 断言）。
- 验证：ui 156 tests / 944 checks / 0 fail；C0 全量 0 error / 0 warning；ctest 117/117。
- 未验证：真机上连接栏四按钮的实际观感（需 Windows RDP 主机）；其它 DPI 下字体回退链可能有差异，但字号取自同一 DPI 规则，且缺失是**字体级**而非字号级（12/15/18/24 px 全部 MISSING）。

## batch976（2026-11-08）手势中途退出可平移后，移动被透传 —— batch971 同族的第三条腿

- 缺陷：`kMouseMove` 分支 `if (!state.dragging || !can_pan) return false;` [READ: src/client/view.cpp:315 修复前]。`can_pan` 每事件重算（`!fit && zoom > 1`），所以按下后若 fit/预设把视图降回 1:1，`can_pan` 变假，**移动被 return false 转发**。
- 后果：远端收到一串没有 button-down 的指针移动，本地手势期间远端指针乱跳。
- 与 batch971 同族：batch971 修了**释放**（dragging 被误清 → 释放逃逸），本条是**移动**逃逸，同一个契约（`view.h` 明示"press, every move and the release are all consumed"）的第三段。逐条核对该契约三段后才发现移动这一路没修。
- 修复：`if (!state.dragging) return false;` 之后立即 `if (!can_pan) return true;` —— 手势中一律消费，只是不再平移。
- 红证：`zoom_pan_moves_stay_consumed_after_the_gesture_stops_panning`；修复前实测 `a move of a consumed pan press was forwarded to the remote (zoom 2.00, fit=1, dragging=1)`，1 断言 FAIL。
- 测试双侧守护：手势结束后（`dragging == false`）的移动必须正常转发，防止"吞掉所有移动"的过度修正。
- 变异 2 组：`return true` 改回 `return false` → 精确复现原缺陷；`!state.dragging` 也 `return true` → 被"手势后移动必须转发"抓住（不同断言）。
- 测试自身修正：初版断言 `pan_x != pan_before` 失败，因为 `pan_x` 从 0 起、向右移动被 clamp 到 0；改为预置 `pan_x=-60` 后再测，避免断言平凡为真/假。
- 验证：view 88 tests / 8089 checks / 0 fail；C0 全量 0 error / 0 warning；ctest 117/117。
- 排除：`probe3.cpp` 实测渲染耗时 0.59–1.12 ms（1:1 / 缩小 1px / 1% / 10% / 25% / 50% / 放大 50%），全部远低于 16.7 ms 预算，**重采样不是性能瓶颈**，该方向已用证据排除（探针已删）。
- 未验证：真机手势观感（需 Windows RDP 主机）。
## batch977（2026-11-08）远端指针"报了却没画"—— 本地箭头被移除、远端箭头不存在

- 缺陷 1：`cursor_visible()` 只判 `cursor_style_ == kArrow` [READ: include/rtsc/client/graphics.h:418 修复前]，而 `DrawCursor` 的前置是"样式可见**且**已有位置" [READ: src/client/graphics.cpp:3136]。后端拿这个答案执行 `SetCursor(nullptr)` [READ: src/ui/window_win32.cpp:693-696]，Microsoft Learn 明确 NULL 会把光标从屏幕移除。服务器先发形状、后发位置（新会话的正常顺序）时，本地箭头被移除而远端箭头一个像素都没画 → 客户区完全没有光标。这是 batch970 同一症状的另一条入口。
- 缺陷 2（镜像）：`pointer_x_/pointer_y_` 初值 `(0,0)` 同时是**合法位置**，位置处理器用 `nx != pointer_x_ || ny != pointer_y_` 判"是否真变化" [READ: src/client/graphics.cpp:384 修复前]，于是首个位置恰为 `(0,0)` 时判为冗余：不标脏、不计数、GUI 渲染门不触发，箭头永不上屏。
- 修复：① `cursor_visible()` 改为 `cursor_style_ == kArrow && has_pointer_`，注释写明"后端把它当作隐藏系统箭头的许可"；② 位置判定改为 `if (!has_pointer_ || nx != pointer_x_ || ny != pointer_y_)`，首个位置必定重绘，真正冗余的重复位置仍为 no-op。
- 红证：`graphics_pointer_is_not_visible_before_a_position_arrives`（修复前 FAIL at `!g.cursor_visible()` 于 7636）与 `graphics_first_pointer_position_at_the_origin_dirties_the_sprite`（修复前 FAIL at 7693 `ApplyFastPathOutput == 1 (got 0)`、7695 `g.dirty()`、7706 `covers`）。
- 变异 A：`cursor_visible()` 退回只看样式 → **6 个测试**变红（含新红证与 5 处同步过的既有断言），说明收紧确实被锁住。
- 变异 B：删掉位置判定里的 `!has_pointer_` → 精确复现缺陷 2（applied 计数、脏区、精灵覆盖三条断言同时红）。首次变异写成 `has_pointer_ == 0xFFFFFFFFu * 0 + false`，那是**等价改写**（`has_pointer_ == 0` 即 `!has_pointer_`），未击穿，已换写法重做并如实记录。
- 同步 6 处既有断言（逐条判定，非批量替换）：`graphics_color_pointer_cache_index_is_not_xor_bpp`、`graphics_default_pointer_draws_arrow_cursor`、`graphics_color_pointer_update_preserves_pointer_state`、`graphics_new_pointer_accepts_32bpp_bgra`、`graphics_reset_pointer_state_clears_cache` 五处改为"只有形状时不可见"并（需要绘制的地方）补位置步骤；`graphics_pointer_mask_rows_are_not_padded` 本就有位置 PDU，语义不变，未改。
- 验证：graphics 181 tests / 8034 checks / 0 fail；C0 全量 0 error / 0 warning；ctest 117/117（28.48s）。
- 未验证：真实会话中指针握手的时序（需可达 Windows RDP 主机，凭据仍受阻于 docs/real-server-investigation.md）。
batch978（2026-11-08）强制视口被服务器桌面尺寸覆盖

计划：
1. [x] 定位：viewport_w/h 在连接后被两处 Resize(desktop) 覆盖。
2. [x] 抽 ShouldAdoptDesktopSize 纯函数 + 两处调用点加守卫。
3. [x] 红证 forced_viewport_wins_over_the_granted_desktop_size（7 断言）。
4. [x] 变异 2 组（各自命中不同断言）。
5. [x] 端到端：window 1280x720（修复前 3840x2160）。
6. [x] 诊断补齐 window WxH 字段（原缺字段导致我误判"修复无效"）。
7. [x] C0 0/0；view_size_tracker 4/31/0；ctest 117/117。

验证方式：
- 红证 = 修复前 ShouldAdoptDesktopSize 次要断言必红（变异即可证）。
- 端到端 = 强制 1280x720 + 3840x2160 桌面，结束时 non-black 像素数 = 1280*720 = 921600（实测 921592，8 像素为黑）。
- 变异 = 改坏 forced 判定后对应断言必红。

下一步（用户新要求，三条并列）：
1. **所有 UI 模式控件必须有效果** — 逐个控件核对：菜单项（缩放 13 档、fit、全屏、连接信息、保存截图、保存连接文件、智能卡、Win 键三态、帮助、断开、Ctrl+Alt+Del、Pause）、连接栏 4 按钮（pin/restore/minimize/close）、系统菜单。核对每个 kCmd* 都有真实处理器且产生可见状态变化。当前已确认 10/10 single kCmd 有处理器；需补 visible-effect 证据。
2. **UI 要好看** — 需实机截图取证（当前只能用窗口级截图，且需可达桌面）。
3. **性能最屌** — 已实测 render 0.6–1.4 ms/call、空闲 CPU 5%、dirty 局部重绘生效；继续找剩余热点。

阻塞（未验证，需用户）：
- 真机 RDP 观感与视觉截图（需可达 Windows RDP 主机 + 凭据）。
batch979（2026-11-08）所有 UI 命令必须在每个窗口模式下都有效果

计划：
1. [x] 审计全部 kCmd* 命令的处理位置（main.cpp 引用计数 + ApplyZoomInput 内部处理）。
2. [x] 定位缺陷：缩放/fit/Ctrl+滚轮整块处理被写在 multi_window 的 else 分支内。
3. [x] 修复：提到 multi_window 之前，消费后 continue；else 只剩坐标映射。
4. [x] 红证 gui_view_commands_run_in_every_window_mode（位置 + 处理块数量两条独立断言）。
5. [x] 变异 2 组（推到分支后 / 复制处理块），各命中不同断言。
6. [x] C0 0/0；view_size_tracker 5/37/0；ctest 117/117；单显示器 headless 端到端正常。

验证方式：
- 结构断言以 `while (windows[wi]->PollEvent(ev))` 为锚点，防止文件其他位置的同名调用蒙混。
- 变异 = 改坏结构后对应断言必红；ANCHOR MISS 视为未注入。

下一步（用户新要求剩余项）：
1. 连接栏 4 按钮（pin/restore/minimize/close）与系统菜单的可见效果审计。
2. UI 视觉质量（需实机截图，当前只能窗口级截图）。
3. 性能继续查剩余瓶颈（已测 render 0.6–1.4ms/call、空闲 CPU 5%）。

阻塞（未验证，需用户）：
- `/multimon` 真机效果（合成服务端只支持单显示器）。
- 真机 RDP 观感与视觉截图（需可达主机 + 凭据）。
batch980（2026-11-08）UI 控件端到端可验证性

计划：
1. [x] 审计发现调试通道无法表达 kUiCommand（能力缺口）。
2. [x] 更严重：注入的 kUiCommand 被送进 pending_input → SendInput → 静默丢弃，通道仍回 injected:1。
3. [x] 修复：新增 InputEventSpec::Kind::kUiCommand(含 command 字段)；解析校验 0/越界；ToUiInputEvent 接线；main.cpp 把 kUiCommand 走 PushEventForTest 投给真实分发器（保留 batch451 溢出上限）。
4. [x] 红证两条 + 变异 2 组（各命中不同断言）。
5. [x] 端到端绿证：zoom=1 fit=true → 注入 cmd7 → zoom=2 fit=false；再注 cmd14 → fit=true。
6. [x] C0 0/0；gui_debug 74/310/0；view_size_tracker 5/37/0；ctest 117/117。

验证方式：
- 红证 = 解析器拒绝 0 / 溢出 / 缺字段，且接受合法命令并正确转换。
- 端到端 = 读 state → 注入 uicommand → 再读 state，两次读数必须不同。
- 变异 = 放宽上界 / 放宽下界，各自击穿对应断言。

下一步（用户新要求剩余项）：
1. 用新通道批量验证其余菜单命令（全屏/智能卡/Win 键三态/断开/截图）。
2. UI 视觉质量（需实机窗口级截图）。
3. 性能继续查剩余瓶颈。

阻塞（未验证，需用户）：
- 连接栏 4 按钮由 Win32 消息路径驱动，headless 无连接栏，无法端到端注入。
- 真机 RDP 观感与视觉截图（需可达主机 + 凭据）。
batch981（2026-11-08）真实窗口端到端 + 帮助对话框视觉修复

计划：
1. [x] 确认本机有可用桌面（win32 用例非 SKIP）→ 窗口级验证可本地做。
2. [x] state 暴露 fullscreen / win_key_mode / smart_card（此前三个模式控件不可观测）。
3. [x] 修复 injected 计数（命令生效却回 0）与配额错算（命令被算进发送队列上限）。
4. [x] 红证 + 变异（删 3 条输出 → 5 断言红）。
5. [x] 真实 win32 端到端：cmd25 三态循环、cmd18 开关、cmd16 全屏、cmd19/22 发送计数、cmd26 退出、cmd21/17 弹窗。
6. [x] 帮助对话框视觉：自绘按钮（#EDECEA→#292C33）、按实测文字高度改高窗口（259→317）、标题放大。
7. [x] 自查假绿：ResizeToContent 只定义未调用 → 断言改为必须出现在 Create 体内。
8. [x] 撤回错误论断（标题栏对比度实测 4.54:1 达标，非缺陷）。
9. [x] C0 0/0；ctest 117/117；gui_debug 77/319/0；connection_dialog 94/546/0。

验证方式：
- 端到端 = 读 state → 注入 uicommand → 再读 state，两次必须不同。
- 视觉 = WGC 窗口截图 + 逐像素取色 + 窗口矩形尺寸对比。
- 变异 = 削弱实现，对应断言必须变红。

下一步：
1. 连接对话框、错误对话框的视觉一致性核对（同一套真实窗口手法）。
2. 主窗口标题栏/菜单在真实 DPI 下的观感。
3. 性能剩余瓶颈。

阻塞（未验证，需用户）：
- 真机 RDP 拖动撕裂/撕裂观感：需可达 Windows 主机 + 凭据。
- /multimon 端到端：合成服务端只支持单显示器。

batch982(2026-11-08)：菜单栏纯白 = owner-draw 才有效

方案：
1. [x] 用探针逐一证伪声明式路线（uxtheme SetPreferredAppMode+FlushMenuThemes 两种模式均 #FFFFFF；MIM_BACKGROUND+普通 MF_STRING 亦 #FFFFFF）。
2. [x] 改为全 owner-draw：MenuItem 记录（label/id/checkable/checked）+ unique_ptr 稳定地址作 item data，WM_MEASUREITEM 量宽高，WM_DRAWITEM 画底盘/文字/勾选。
3. [x] 补齐 owner-draw 丢掉的两件事：GetMenuStringW 不再返回文字（改为行为探测）、CheckMenuItem 不再画勾（改为记录 + 自绘勾选）。
4. [x] 新增 gui_menu_owner_draw_paints_the_plate_and_light_text：真实 WM_DRAWITEM 打进 DIB，断言底盘 #1E1F24、存在浅色像素、种子色被覆盖。
5. [x] 修好 window_win32_save_screenshot_menu_raises_command：按 GetMenuItemID 遍历 + 行为探测（自绘项无法按文字定位）。
6. [x] 修掉 window_win32_connection_bar_restore_exits_fullscreen 的偶发失败（HEAD 即存在，本轮 4/8 失败）：改为排空非命令事件直到命令到达。
7. [x] 三类变异均变红：删 MF_OWNERDRAW（owned==total 红）、文字色改黑（light>0 红）、底盘改白（plate==0x001E1F24 红）。
8. [x] 真实 win32 GUI 截图取证：菜单栏像素 #1E1F24，标签为浅色（连接(C) 查看(V) 帮助(H)）。
9. [x] C0 全量 0 error 0 warning；ctest 117/117；rtsc_ui_tests 159 tests/970 checks/0 fail（8 连跑 0 失败）。

验证方式：
- 视觉 = WGC 窗口截图 + 逐像素取色（不是看代码推断）。
- 结构 = 真实 HMENU 的 MIIM_FTYPE 必须每项带 MFT_OWNERDRAW。
- 渲染 = 真实 WM_DRAWITEM 打进 DIB 后读像素。
- 变异 = 改坏实现，对应断言必须变红。

下一步：
1. 错误对话框视觉核对（同一深浅双色方案）。
2. 主窗口在真实 DPI 下的观感。
3. 性能剩余瓶颈。

仍未验证（需用户配合）：
- 真机 RDP 拖动/撕裂观感（须可达 Windows 主机 + 凭据）。
- /multimon 视觉效果（合成服务端只支持单显示器）。


batch983(2026-11-08)：错误对话框正文不可见 = 两套几何公式漂移

方案：
1. [x] 真实 GUI 触发连接失败并截图：标题可见、卡片正文空白，取证缺陷。
2. [x] 用实测参数（120 DPI、单行消息）算出 body 矩形倒挂 47px，确认根因。
3. [x] 抽出纯模型 error_dialog_layout.{h,cpp}：卡片高度由内容推出、卡片底边由高度推出、body 由卡片推出，只有一套公式。
4. [x] 窗口代码改为消费 ComputeErrorDialogLayout() 的矩形，删除 detail.size()/52 与 ButtonRect 的独立算法。
5. [x] 正文高度改为 GDI DT_CALCRECT|DT_WORDBREAK 实测（第一版字符估算把三行算成两行，裁掉 .invalid）。
6. [x] 测试改为对独立 GDI 测量断言，而不是对模型自身的 required_body_height 断言（避免同义反复假绿）。
7. [x] 四个突变全部变红：测量写死两行 / 忽略测量改估算 / 忽略 DPI / body 矩形倒挂。
8. [x] 真实窗口复验：正文可见；三行文本完整（窗口 256→277px 随行数增长）。
9. [x] C0 全量 0 error 0 warning；ctest 117/117；connection_dialog 100 tests / 845 checks / 0 failing。

验证方式：
- 视觉 = WGC 窗口截图 + 逐像素 / 字形行扫描（不是看代码推断）。
- 排版 = 对独立 GDI DT_CALCRECT 结果断言，模型若用估算则对不上。
- 变异 = 改坏测量/DPI/矩形方向，对应断言必须变红。

下一步：
1. 主窗口在真实 DPI 下的观感。
2. 主窗口/工具栏/连接栏的整体视觉一致性核。
3. 性能剩余瓶颈。

仍未验证（需用户配合）：
- 真机 RDP 拖动/撕裂观感（须可达 Windows 主机 + 凭据）。
- /multimon 视觉效果（合成服务端只支持单显示器）。


batch984(2026-11-08)：大剪贴板 + 死 socket 导致 UI 帧率 694→1.1

方案：
1. [x] 真实会话取证：同一构建两种状态帧率差 600 倍（732 fps vs 1.1 fps）。
2. [x] 给 channel write failed 加 channel id 定位到 id=1005 (cliprdr)。
3. [x] 实测本机剪贴板 DeviceIndependentBitmap = 14,131,252 字节；14131252/1621.9≈8713，与 write_failed=8713 精确吻合，确认是一个 payload 被切 8800 片而非循环重发。
4. [x] 根因：CliprdrClient::SendFn 返回 void，chunk 循环无法得知失败，socket 已死仍推完 8713 片且每片同步 printf。
5. [x] 修法：新增 ReliableSendFn（与 rdpdr/rdpsnd 同款 seam），SendPdu 首个失败 break；GUI 接 SetReliableSendFn。
6. [x] 红证：把 break 改回继续，attempts<=2 变红；恢复后全绿。
7. [x] 端到端：同会话剪贴板 13MB 时 723-732 fps、writeFail=0；修复前同条件 1.1-7.4 fps、writeFail=8713。
8. [x] C0 全量 0 error 0 warning；ctest 117/117；cliprdr 159 tests / 863 checks / 0 failing。

验证方式：
- 性能 = 读取进程真实 fps 行（同一构建、同一会话，只改剪贴板状态）。
- 因果 = 失败次数与 payload 字节数做除法核对，而不是只看计数。
- 修复 = 红证（去掉 break 必红）+ 绿证（恢复后绿）+ 端到端 fps。

下一步：
1. 主窗口在真实 DPI 下的观感。
2. 拖动内部窗口时的撕裂（需可达 Windows RDP 主机，仍未验证）。
3. 其他通道是否也有“死 socket 继续推”的同型缺陷（rdpdr/rdpsnd 已有 seam，需核对是否都已接线）。

仍未验证（需用户配合）：
- 真机 RDP 拖动/撕裂观感（须可达 Windows 主机 + 凭据）。
- /multimon 视觉效果（合成服务端只支持单显示器）。

## Batch985：阻塞 send 冻死 UI 线程 [x]
- [x] 定位：cdb 栈 `WS2_32!send`、Responding=False、CPU 增量 0；`Transport::Write` 无时间上限。
- [x] 修复：新增 `kWriteStallTimeoutMs=5000`，Write 改 select/poll 分片等待可写；Windows+POSIX 两实现同步。
- [x] 红证 `write_is_bounded_when_the_peer_never_reads`（修复前 20.2 s 卡住 exit=1）；变异（超时分支改 continue）再红；恢复全绿。
- [x] 端到端回归：挂起服务端 + 注入 600 事件，GUI 保持 Responding=True，/debug 正常应答。
- [x] C0：全量 ninja exit=0 无 error/warning；ctest 117/117。


## Batch986：模态对话框让调试通道失联 [x]
- [x] 用 /debug 逐个验证 UI 模式控件：13 个 zoom 预设、fit、fullscreen、smartcard、winkey、resize 全部有效（state 前后对比）。
- [x] 定位：模态对话框用 GetMessageW 阻塞泵，无人 drain 命令队列 → /debug 全部超时。
- [x] 修复：HelpDialog/ConnInfoDialog 改 PeekMessageW+DrainCommands+Sleep(10)，新增 PendingCommandQueue::AnswerAllWith() 显式拒绝。
- [x] 红证 ui_debug_answer_all_wakes_every_waiter；变异（改空实现）红 → 恢复绿。
- [x] 端到端：kCmdHelp/kCmdConnectionInfo 在 1 s 内返回明确模态拒绝。
- [x] C0：全量 ninja exit=0 无 error/warning；ctest 117/117。

下一步：
1. 默认渲染路径是 GDI（无 RTSC_RENDER 时 kGdi），GDI 路径只有 InvalidateRect→WM_PAINT→BitBlt，没有任何 vsync；D2D 路径才有 D2D1_PRESENT_OPTIONS_NONE。用户描述的"没垂直同步的撕裂"需要在真实 RDP 主机上确认是哪条路径。
2. 真实 RDP 拖动/撕裂观感仍需可达 Windows 主机 + 凭据（未验证）。

## Batch987：帧边界（撕裂的结构性根因）[x]
- [x] 定位：客户端声明了 kCmdFlagFrameMarker 能力、协议层能解析 TS_FRAME_MARKER，但 ApplySurfaceCommands 直接丢弃（原 graphics.cpp:969 "nothing to blit"）。
- [x] 后果：一帧被拆成多块 SET_SURFACE_BITS，每块落地即标脏 → 渲染循环可能呈现半帧 = 用户说的"没垂直同步的撕裂"。
- [x] 修复：BEGIN/FIRST 开帧、END/LAST 闭帧；帧内像素照常 blit 但脏区延迟到 END 一次性发布；BEGIN 遇已开帧（丢 END）先发布旧帧；END 无 BEGIN 计数拒绝。新增 frame_open()/frames_completed()/frame_marker_reject_count()。
- [x] 红证 graphics_frame_marker_holds_the_dirty_region_until_end（走公开入口 ApplyFastPathOutput）；变异（帧内立即发布）红 → 恢复绿。
- [x] 另覆盖：无帧标记仍立即发布、END 无 BEGIN 被拒、丢 END 仍发布、FIRST/LAST 为边界。
- [x] 删掉自己在内部函数写的不可达短帧守卫（V6）。
- [x] C0：全量 ninja exit=0 无 error/warning；ctest 117/117。

下一步：
1. 渲染循环可显式遵守 frame_open()（当前靠脏区不发布已足够，属加固）。
2. 真实 RDP 主机确认撕裂消失（仍需可达主机 + 凭据，未验证）。

## Batch988：帧门控下沉到唯一发布点 + RDPGFX 接上帧边界 [x]
- [x] W9 复核发现 batch987 留了死代码：`frame_regions_` 定义了、clear 了、for 循环遍历了，却**从没有一处 push_back** —— 空循环。V8「定义但产品代码零引用即未落地」，删除。
- [x] 结构性缺陷：987 的帧门控只在 `ApplyOneSurfaceCommand` 里。`ApplyRdpGfxSolidFill`、orders、pointer 全部绕过它 —— 只要服务器改用 RDPGFX 或混合路径，撕裂立刻回来。
- [x] 修法（下沉）：`MarkDirtyRect` 变成唯一咽喉点，帧内只累积 `frame_dirty_` 不发布；原合并算法整体搬到 `PublishDirtyRect`。所有脏区标记（`MarkSurfaceRectDirty` / `MarkOffscreenRectDirty` / `MarkTargetRectDirty` / `mark_all_dirty`）本来就都走它，现在自动受帧约束。
- [x] 公开 `OpenFrame()` / `CloseFrame()`（返回 bool），fast-path Frame Marker 与 RDPGFX START/END_FRAME 共用同一状态机，两协议不可能各说各话。
- [x] 接上 RDPGFX：`main.cpp` 的 `set_end_frame_callback` 从空 lambda `[](const RdpGfxEndFrame&){}` 改为 `CloseFrame()`；`set_start_frame_callback` 从空 lambda 改为 `OpenFrame()`。
- [x] `CloseFrame` 无开帧时 `++frame_marker_reject_count_` 并返回 false（END 无 BEGIN 属乱序）。
- [x] 红证：`graphics_frame_holds_a_solid_fill_too`（SOLIDFILL 在帧内不得发布）、`rdpgfx_pipeline_start_frame_holds_the_dirty_region`（真实 START_FRAME/WIRE_TO_SURFACE/END_FRAME 走完整 channel→callback→pipeline 链）。
- [x] 变异三组全红：① 门控条件恒假 → 4 graphics 测试红；② `PublishDirtyRect` 加恒假前置 → 4 测试 16 处红；③ 删 `rdpgfx_client.cpp` 的 `start_frame_(p)` 派发 → 端到端测试 4 处红。全部恢复后 117/117。
- [x] C0：`ball.ps1` exit=0，无 error/warning；`ctest -j 8` 117/117。

教训（写入 discover/memory）：
- 「修在一个函数里」不等于「修在一条路径上」。判决点必须放在所有写入者都必经的单一收口处，否则下一个调用者一出现缺陷就复活。
- 变异被告绿要先查构建是否真的重跑：`Copy-Item` 恢复备份会带回**旧 mtime**，ninja 判定 up-to-date，跑的是变异体二进制。

下一步：
1. 真实 RDP 主机确认撕裂消失（需可达主机 + 凭据，未验证）。
2. 渲染循环是否显式遵守 `frame_open()`（当前脏区不发布已足够）。


## Batch989：系统“另存为”对话框把整条 /debug 通道黑掉 [x]
- [x] 缺陷（与 batch986 同型，入口不同）：`kCmdSaveScreenshot`（23）/`kCmdSaveConnectionFile`（24）弹的是 **Win32 系统**文件对话框（`GetSaveFileNameW`）。它自带模态消息循环，而渲染循环是唯一 drain 调试队列的东西 —— 对话框一开，`/debug` 全部 `ui thread did not answer`（实测 5003 ms 超时），与 UI 卡死无法区分。
- [x] batch986 只修了 HelpDialog/ConnInfoDialog 两个**自有**对话框，漏了这两个**系统**对话框。同一语义（模态拥有消息循环）必须枚举全部承载者。
- [x] 修法：复用既有闸门 `SetModalReportsAllowed()`（`--ui-debug-port` 时为 false，语义正是「自动化不许弹模态」）—— 自动化时用 `DefaultSavePath(dir, name)` 推导路径而不弹框，交互式保持原对话框。
- [x] 新增 `DefaultSavePath()`（`screenshot_save.{h,cpp}`，平台中立可单测）；`main.cpp` 用 `GetModuleFileNameW` 推出 `save_directory`。
- [x] 红证（端到端对照）：修复前 `kCmdSaveConnectionFile` 后 1500 ms 再 ping 实测 `elapsed_ms=6963 / "ui thread did not answer"`；修复后同序列 `elapsed_ms=2020 / pong`，`rtsc-screenshot-*.bmp`（5242934 B）与 `rtsc-connection.rdp`（455 B）都落盘。
- [x] 单元测试 `default_save_path_joins_dir_and_name`（尾分隔符不翻倍、空参数返回空）。
- [x] 变异两组全红：① `DefaultSavePath` 的 `||` 改 `&&` → 2 处断言红；② `main.cpp` 闸门恒真 → 端到端重现 `ui thread did not answer`（6963 ms）。恢复后 C0 全绿。
- [x] C0：`ball.ps1` exit=0 无 error/warning；`ctest -j 8` 117/117。

下一步：
1. 缺陷 A：zoom 100% + 窗口小于桌面时右侧/底部区域无法到达（无滚动条，`can_pan` 要求 `zoom > 1.0`）。
2. 真实 RDP 主机确认撕裂消失（需可达主机 + 凭据，未验证）。



## Batch990：1:1 不等于“图能放下” —— 小窗口里的远端区域不可达 [x]
- [x] 缺陷定位：`view.cpp` 的 `can_pan = !fit && zoom > 1.0` 把**几何事实**（图像大于视口）错当成**缩放状态**的代理。800x600 窗口 + 1280x1024 远端 + zoom 100% 时，右侧 480px / 底部 424px 永远看不到：`ComputeViewTransform` 在 `zoom <= 1` 分支把所有原点强制钳到非负，全仓又没有滚动条（grep `WS_VSCROLL|SB_VERT|SetScrollInfo` 无输出）。
- [x] 根因（第一性原理）：能否平移只由“缩放后的图像是否超过视口”决定。缩放值不是判据——1:1 也可能溢出，0.75 也可能。旧代码把两个正交概念合并成一个变量，于是无法表达“1:1 且溢出”。
- [x] 新增纯函数 `ViewCanPan(src_w, src_h, view_w, view_h, zoom, fit)`：溢出（任一轴 `llround(src*zoom) > view`）才可平移；fit 永不可；几何未知（任一维 ≤ 0）回退 `zoom > 1.0`，保持全部旧调用方语义。
- [x] `ComputeViewTransform` 的锚点改为**按轴独立**：zoom ≤ 1 且该轴溢出 → 左上锚（守住 `smartsizing_off_*` 契约），否则居中锚。钳制范围统一为 `[min(0, dst-size), max(0, (dst-size)/2)]`，溢出轴因此可到达两端。
- [x] `ViewTransform::pan_x/pan_y` 原本声明但**零写入零读取**（V8 未落地）——现在由 `ComputeViewTransform` 写入钳制后的实际偏移，front-end 据此回写 `ZoomState`，长距离拖动不再累积不可见偏移。
- [x] `ApplyZoomInput` 新增 `GeoView` 重载；两参重载传未知几何。删除三处“`zoom <= 1.0` 就把 pan 清零”——那正是 1:1 不平移的第二个源头。
- [x] **关键纠正（反思）**：最初打算让 1:1 溢出时左键也平移，端到端取证才发现 `/debug` 鼠标事件默认**转发远端**，左键在 1:1 属于远端点击；吞掉它会让小窗口下的远端桌面无法点击。改为：放大时左键平移（保持既有手势），1:1 溢出时**中键**平移，左键永远归远端。任何按键在本地手势期间的按下/释放都消费（远端没见过按下，不能收到孤立释放）。
- [x] 测试：`one_to_one_overflow_can_reach_the_far_corner`、`view_can_pan_is_a_geometry_predicate`、`one_to_one_drag_pans_only_when_the_image_overflows`、`one_to_one_pan_survives_a_zoom_preset`、`pan_gesture_swallows_every_press_and_release_it_did_not_forward`、`gui_debug_input_is_local_only_when_asked`。旧断言 `zoom 1.1→1.0 时 pan 归零` 定性为**期望过期**（规格变更），改为按 1.0/1.1 比例缩放后的值。
- [x] 变异三组全红：① 按轴独立 → 单轴判断（6 测试 16 断言红）；② `ViewCanPan` 恒真（7 断言红）；③ 溢出判定 `||` → `&&`（3 断言红）；④ 回退旧钳制（17 断言红，即缺陷本身的红证）。恢复后全绿。
- [x] 端到端（`--ui-debug-port` + `/debug`）：800x600 视口、1280x1024 桌面、zoom 100%，中键拖动后 `pan=(-480,-424)`（正好 `1280-800` / `1024-600`），两张 BMP 逐字节对比 1439974/1920000 不同。
- [x] 调试通道新增 `InputIsLocal`（`"local":true`）：默认仍转发远端，只有显式要求才投递到本地窗口队列——否则本地视图手势根本无法自动化验证。`state` 新增 `pan_x/pan_y`。
- [x] C0：`ball.ps1` exit=0，无 error/warning；`ctest -j 8` 117/117。

教训（写入 memory）：
- “A 蕴含 B”不等于“B 蕴含 A”。`zoom > 1` 逻辑蕴含“溢出”，反之不成立；用蕴含方向相反的量做判据，必然漏掉反例。
- 端到端取证先于设计定案：左键平移的“自然”设计会吞掉远端点击，只有真跑一次才暴露。

下一步：
1. 真实 RDP 主机确认撕裂消失（需可达主机 + 凭据，未验证）。
2. `/multimon` 端到端（合成服务端只支持单显示器，未验证）。


## Batch991：渲染前排空已到达的 PDU（撕裂假设的证伪与部分改进）[x]

### 起因与假设
用户报告：连接远端桌面后拖动里面的窗口，屏幕像“没开垂直同步”一样撕裂。

取证链：
- 服务端把一帧拆成多个 ≤16KB 的 MCS 段发送（`server.cpp:1937` 每个 band 一次 `SendRawUserData`）。
- 客户端 `Pump()` 每次只读 16KB（`client.cpp:460-462`），渲染循环每轮只 `Pump` 一次（`main.cpp:3446`）。
- 推论（当时）：一帧要几十轮循环，每轮都渲染 → 一帧被拆成几十次呈现 → 撕裂。

### 实现
新增 `Client::PumpDrain(transport, error, max_reads=64)`：循环 `Pump` 直到 `pump_data_calls_` 不再增长（socket 暂空）或达上限；返回携带数据的读次数，失败返回 -1。主循环改用它。

### 决定性对照实验（推翻主假设）
同一合成场景（1280x1024 测试图案，服务端 1s 刷新），`fps:` 行对照：
- 单次 Pump（修复前）：rendered/s = 13, 5, 4, 4；loop/s = 997, 631, 708, 624
- PumpDrain（修复后）：rendered/s = 11, 4, 4, 4；loop/s = 322, 300, 380, 384

两者 rendered/s 基本相同。原因：循环本身跑到 300+ 次/秒，16KB/轮 ≈ 4.8MB/s，已超过一帧 5.2MB 的到达速率。**数据不是“堆在 socket 里等排空”，而是按链路速率连续到达**，所以排空没有可测收益。

### 结论（必须如实标注）
- `PumpDrain` 是**严格更正确**的：渲染前不遗留已排队数据，避免“本可一次画完却分两次”。已合入。
- 但它**未能证明**修复了用户报告的拖动撕裂。真正的撕裂机制仍未定位（候选：GDI `InvalidateRect` + `WM_PAINT` 与渲染循环的异步、D2D/GDI 双路径、远端自身重绘节奏）。**未验证**。
- 之前 987/988 的帧闸门只覆盖 Fast-Path Frame Marker 与 RDPGFX START/END_FRAME；**合成服务端两者都不发**，走的是经典慢路径位图，无任何帧边界。

### 本轮严重操作偏差（已纠正）
连续三次用“字符串索引切除”修改测试文件，误删 `test_graphics.cpp` 全文（7992 行）与 `test_client.cpp` 片段。恢复方式：`git cat-file blob HEAD:<path>` 取原始字节写回（未用 checkout/reset/restore）。教训：**禁止以 IndexOf + Remove 修改整文件**；只能用 edit 工具、或唯一锚点的 Replace，且必须先备份、改后核对行数与 `git diff --stat`。

### 验证
- 单测：`client_pump_drain_reads_until_the_socket_empty`（空 socket 一次读、max_reads=0 不做 IO、-1 报错并带原因）。
- 变异：`if (pump_data_calls_ == data_before && false)` 使测试红（2 断言）；恢复后绿。
- C0：`ball.ps1` exit=0 无 error/warning；`ctest -j 8` 117/117。
- 修正 `discover.md` 结尾缺换行（`agent_memory_files_stay_valid_utf8` 会红）。

下一步：
1. 撕裂真正机制未定位——需在可达的真实 RDP 主机上用 `--ui-debug-port` 观察 `present`/`dirty` 时序，或复现“远端窗口拖动”的连续更新流。**未验证**。
2. `/multimon` 端到端（合成服务端仅单显示器）。**未验证**。


## Batch992：自动化模式下帮助/连接信息对话框会卡死整条调试通道 [x]

### 起因
逐项端到端验证“所有 UI 模式控件必须有效果”：用 `/debug` 注入 12 个 uicommand 并读 `state` 对比。
结果：FIT(14)/SMART(15)/FULL(16)/SCARD(18)/WINKEY(25 四态循环)/缩放预设 全部状态真实改变；
CONNINFO(17) 与 HELP(21) 之后调试通道被阻塞。

### 根因（定位行 → 原因 → 原意图 → 错误假设 → 防再犯）
- 定位：`main.cpp` 的 `ShowHelpDialog(...)` 与 `ShowConnectionInfoDialog(...)` 直接调用，未过闸门。
- 原因：两个对话框内部持有模态消息循环（`PeekMessageW` + `DrainCommands` + `Sleep(10)`），并在期间对队列里的一切命令回 `"a modal dialog is open; only dialog commands are available"`。
- 原意图（batch986）：模态时不伪装超时，显式拒绝——这本身是对的。
- 错误假设：以为“有内部 drain 就够了”。在 `--ui-debug-port` 自动化运行里根本没人关闭对话框，所以拒绝是**永久**的：注入 HELP 即把整条调试通道单向锁死。
- 防再犯：`--ui-debug-port` 的语义是“无人值守”，而 989 已确立“自动化不许弹模态”。所有模态入口必须共用 `ModalReportsAllowed()` 闸门，而不是各自实现 drain。

### 修复
两处调用改为 `ModalReportsAllowed() ? <对话框> : <非模态输出>`：
- HELP：打印 `help: no dialog in automation mode (version …)`。
- CONNINFO：调用 `collect()` 后打印 `connection info: <remote> | <session type> | <protocol> | <fps>`（只用 `SessionInfo` 真实存在的字符串字段）。
交互式（无 debug 端口）行为不变。

### 验证
- 红证 `gui_modal_dialogs_are_gated_for_automation`（源码结构断言：每个模态调用点前必须有 `ModalReportsAllowed()` 且同一语句块内无 `continue` 分隔）。修复前 2 断言红，修复后绿。
- 端到端：`--ui-debug-port` 下注入 HELP 后，`ping` 与 `state` 均恢复（`ok=True zoom=1`），日志出现 `help: no dialog in automation mode`。
- 变异：`if (ModalReportsAllowed())` → `if (true)` 使红证变红（1 断言）；恢复后绿。
- C0：`ball.ps1` exit=0 无 error/warning；`ctest -j 8` 117/117。

### 12 个 UI 命令端到端实测结果
FIT/SMART/FULL/SCARD/WINKEY(4 循环)/ZOOM 预设：状态真实改变，`ok=True`。
CONNINFO/HELP：修复后不再阻塞，改为输出文本。
SAVE_SCREENSHOT(23)/SAVE_CONNECTION_FILE(24)：989 已验证自动化下走 `DefaultSavePath` 并落盘。
SEND_CTRL_ALT_DEL(19)/SEND_PAUSE(22)/DISCONNECT(26)：发送/关闭路径，需要真实服务端确认远端效果，**未验证**。

下一步：
1. 撕裂真因仍未定位（需真实主机）。
2. SEND_CTRL_ALT_DEL / SEND_PAUSE 的远端效果未验证。


## Batch993：撕裂真因（一帧被切成多次呈现）[x]

### 起因
第 993 轮继续追“拖动远端窗口时画面撕裂，像游戏没开垂直同步”。
batch991 的 PumpDrain 方向正确但默认上限 64 读，等于没排空。

### 根因（定位行 → 原因 → 原意图 → 错误假设 → 防再犯）
- 定位：`src/server/server.cpp:1919-1938` 一帧拆成 342 个 ≤16KB 的 MCS band PDU；
  `include/rtsc/client/client.h:198` 的 `PumpDrain` 默认 `max_reads = 64`。
- 原因：慢路径无任何帧边界（不发 FrameMarker、不发 RDPGFX START/END_FRAME），
  客户端每轮只读 64×16KB = 1MB，而一帧 1280×1024 需要 5.24MB（342 PDU），
  于是**一帧被切成 3~5 次呈现**。
- 原意图：batch991 想“排空到 socket 空再呈现”。
- 错误假设：以为“排空”天然成立，没意识到上限会截断；更没意识到**单次
  quiescence 也不是帧边界**。
- 防再犯：无帧边界的协议上，“画面完整”必须有显式判据，不能靠“读完就画”。

### 证据链
- 实测（1280x1024，上限 64）：`dirty` 只有 46~445 行、rendered 3-5/s。
  `[BASH: fps: ... dirty 1280x46 calls 2 ... dirty 1280x445 calls 3]`
- 上限改 512（>342）：`dirty 1280x1024 calls 1`、rendered 1/s。
  `[BASH: fps: 316.5 loop, 2.0 rendered ... dirty 1280x1024 calls 2]`
- 加临时诊断（1920x1080）暴露更深一层：一帧跨两次突发。
  `[BASH: pump: reads=515 idle=0 bytes=8022911 dirty=0,0 1920x1080]`
  `[BASH: pump: reads=20 idle=1 bytes=323967 dirty=0,1038 1920x42]`
  → 515 读把 0..1038 行画好，socket 停一下，再 20 读补 1038..1080。
  **一次静默不是帧边界**，按它呈现就是上帧覆盖下帧的横撕裂。

### 修复
1. `Client::PumpDrain(transport, error, bool* reached_idle, int max_reads)`：
   显式区分“socket 静默”与“预算用尽”。
2. 呈现门控：`idle_drain_streak >= 2` 才认为画面完整；单次静默不算。
3. 预算按表面尺寸算（`w*h*4/16KB + 8`，上限 8192 读），不再用固定常数。
4. 饥饿兜底按**缺失画面数**（120）而非毫秒：时间阈值会在一次大重绘内部
   提前触发（515 读耗时远超任何毫秒阈值），把撕裂带回来。

### 验证
- 红证 `client_pump_drain_reports_whether_it_reached_idle`（tests/test_client.cpp）：
  修复前 `busy_idle` / `overlong_idle` 应为 false 却为 true（2 断言红），修复后绿。
- 红证 `gui_presents_only_after_the_picture_is_whole`（tests/test_ui.cpp，源码结构断言）。
- 变异：`reached_idle = false` → `true` 使 2 断言红；`>= 2` → `>= 1` 使 2 断言红。
  均已恢复。
- 端到端三分辨率，每次刷新只呈现一次完整帧：
  `[BASH: 1280x1024 dirty 1280x1024 calls 1]`
  `[BASH: 1920x1080 dirty 1920x1080 calls 1]`
  `[BASH: 2560x1440 dirty 2560x1440 calls 1]`
- C0：`ball.ps1` exit=0；`ctest -j 8` 117/117；`rtsc_ui_tests` 161 tests / 978 checks。

### 未验证 / 遗留
- 真实 Windows 主机 + 拖动远端窗口的现场复现（本环境只有合成服务端）。
  修复的判据是“呈现粒度=整帧”，不是“用户主观看不到撕裂”。
- 若真实服务端用 fast-path 发 `kFrameMarker`，`surface.cpp:982` 已能利用；
  但 `FastPathUpdateCode`（include/rtsc/proto/share.h:203）里没有帧标记码，
  说明快路径侧的帧边界尚未接线。**未验证**，列为后续。
- 默认渲染仍是 GDI（`RendererFromEnvironment` 无 `RTSC_RENDER` → kGdi）。

下一步：
1. 真机确认拖动远端窗口不再撕裂。
2. 评估快路径是否需要在 `FastPathUpdateCode` 之外单独识别帧标记。


## Batch994：Surface Commands 能力位用错编号，真机永远收不到 Frame Marker [x]

### 起因
batch993 用“连续两次 socket 静默”作为画面完整的判据。那是经验判据，只在
服务端不发任何帧边界时才是唯一选择。本轮检查“真机到底有没有帧边界”。

### 根因（定位行 → 原因 → 原意图 → 错误假设 → 防再犯）
- 定位：`include/rtsc/proto/capabilities.h:493-496`
  `kCmdFlagSetSurfaceBits = 0x00000001`、`kCmdFlagFrameMarker = 0x00000004`。
- 原因：**把 Surface Command 的 type id 当成了 capability flag**。
  [MS-RDPBCGR] 2.2.9.2 的命令 id 是 0x0001/0x0004/0x0006；
  而 2.2.7.2.10 的 `cmdFlags` 是另一套位：0x02/0x10/0x40。
- 后果：客户端在 Confirm Active 里宣告 `cmdFlags = 0x00000005`——一个规范里
  没有的位组合。真实 Windows 服务器因此**从不发 Frame Marker**，
  客户端只能靠静默判据，也就永远拿不到协议级帧边界。
- 错误假设（上一轮我写进 plan 的）：“快路径没有帧标记码，所以帧边界未接线”。
  实际 `FastPathUpdateCode::kSurfaceCommands` → `ApplySurfaceCommands` →
  `surface.cpp:982 kFrameMarker` 是通的，能力集也在 `capabilities.cpp:1021`
  宣告——只是宣告了**错误的位**。
- 防再犯：协议常量的数值必须有权威出处的测试；只比较自身符号的测试是假测试。

### 修复
1. `kCmdFlagSetSurfaceBits = 0x00000002`、`kCmdFlagFrameMarker = 0x00000010`，
   新增 `kCmdFlagStreamSurfaceBits = 0x00000040`（仍未宣告：payload 未渲染）。
2. 呈现门控改为**协议边界优先**：
   `protocol_framed = frames_completed() > 0`，
   `protocol_ready = protocol_framed && !frame_open()`；
   有边界时立即呈现，只有服务器从未发过边界时才退回双静默判据。
3. 饥饿兜底只对“真正被拦下”的轮次计数（`blockable`）。

### 权威依据
- [MS-RDPBCGR] 2.2.7.2.10 TS_SURFCMDS_CAPABILITYSET：
  SURFCMDS_SETSURFACEBITS 0x00000002 / SURFCMDS_FRAMEMARKER 0x00000010 /
  SURFCMDS_STREAMSURFACEBITS 0x00000040。
- 同表亦见 xrdp `common/ms-rdpbcgr.h`、FreeRDP `settings_types.h`、
  go-rdp `cap_surface.go`、rdp-proto `surfcmd.rs`（四处一致）。

### 验证
- 红证 `surface_commands_flags_use_the_specification_bits`：
  修复前实际 flags=0x5，规范应为 0x12（5 断言红）；修复后绿。
- 红证 `gui_prefers_the_protocol_frame_boundary_over_quiescence`（2 断言红→绿）。
- 变异：`kCmdFlagSetSurfaceBits` 改回 0x1 → 3 断言红；
  `protocol_ready` 去掉 `!frame_open()` → 2 断言红；
  `blockable` 恒 true → 1 断言红。均已恢复。
- 回归发现并修正：本轮第一次改动后合成服务端出现 `dirty 1920x48`
  （饥饿计数无条件累加导致强制呈现局部帧）。改用 `blockable` 后恢复
  `dirty 1920x1080 calls 1`。新增断言锁定该条件。
- 端到端（1920x1080，合成服务端无 Frame Marker）：
  `[BASH: fps: ... dirty 1920x1080 calls 1]` × 8 连续窗口。
- C0：`ball.ps1` exit=0；`ctest -j 8` 117/117；
  capabilities 62/413、ui 162/984、client 61/352 全绿。

### 未验证
- 真实 Windows 主机上确认 Frame Marker 现在确实被发送（需要真机抓包）。
  可验证的间接证据：flags 从 0x5 变 0x12，与规范表一致。
- 若真机发送 Frame Marker，双静默判据不再生效，呈现延迟降低一帧。


## Batch995：FASTPATH_OUTPUT_SUPPORTED 常量用成了 NO_BITMAP_COMPRESSION_HDR [x]

### 起因
batch994 修好 Surface Commands 能力位后，按“同类缺陷扫查”（V7 同型排查）
检查 `capabilities.h` 里所有 `static constexpr` 协议常量。

### 根因（定位行 → 原因 → 原意图 → 错误假设 → 防再犯）
- 定位：`include/rtsc/proto/capabilities.h:230`
  `kFastpathOutputSupported = 0x0400`。
- 规范 [MS-RDPBCGR] 2.2.7.1.1 extraFlags：
  FASTPATH_OUTPUT_SUPPORTED = **0x0001**、NO_BITMAP_COMPRESSION_HDR = **0x0400**、
  LONG_CREDENTIALS_SUPPORTED = 0x0004、ENC_SALTED_CHECKSUM = 0x0010。
- 原因：把相邻的 NO_BITMAP_COMPRESSION_HDR 的值当成了 FASTPATH_OUTPUT_SUPPORTED。
- 影响面（逐个调用点追溯，V7）：
  1. `src/server/server.cpp:470` —— 合成服务端的 Demand Active 宣告了错误位，
     于是服务端自称不支持 fast-path 输出。**只影响合成服务端**。
  2. `src/proto/capabilities.cpp:903` —— 真实客户端路径写的是字面量 0x0001，
     **本身正确**，所以真机不受此常量影响。此前 batch994 的结论仍然成立。
  3. `tests/test_capabilities.cpp:241` —— 把 0x0400 写死成期望值，把缺陷固化。
  4. `tests/test_capabilities.cpp:891` —— 断言“默认客户端能力不宣告 fast-path”，
     与实现（一直发送 0x0001）自相矛盾，且与 [MS-RDPBCGR] 2.2.7.2.10 的
     “宣告 Surface Commands 就必须同时宣告 FASTPATH_OUTPUT_SUPPORTED”冲突。
- 防再犯：协议常量的字面值必须有独立断言；一条测试把错误值写成期望时，
  它就从“测试”变成了“缺陷的纪念碑”。

### 修复
1. `kFastpathOutputSupported = 0x0001`，新增 `kNoBitmapCompressionHdr = 0x0400`。
2. `general_set_is_24_bytes` 的期望从 0x0400 改为 0x0001。
3. `default_client_capabilities_omit_server_only_sets` 改为断言该位**必须置位**，
   并说明规范依据（Surface Commands 强制配套）。
4. 新增 `general_extra_flags_use_the_specification_bits`：断言三个常量的字面值，
   并显式断言 fastpath 不等于 0x0400。

### 验证
- 红证：修复前 3 断言红（`general_set_is_24_bytes` 期望 0x0001 得到 0x400；
  `general_extra_flags_use_the_specification_bits` 2 红；
  `default_client_capabilities_omit_server_only_sets` 1 红 = 共 4 断言）。
- 变异：常量改回 0x0400 → 3 个测试 4 断言红；恢复后全绿。
- C0：`ball.ps1` exit=0；`ctest -j 8` 117/117；capabilities 63/417。
- 行尾：两个文件改动前后均 564/0、1268/0（纯 CRLF），无 LF-only 泄漏。

### 未验证
- 合成服务端宣告修正后，客户端是否因此改走 fast-path 输出路径（服务端目前
  的 `SendFrame` 仍走慢路径 bitmap，见 server.cpp:1919-1938）。**未验证**，
  这是服务端输出侧的另一件事，不影响真机。


## Batch996：协议常量全量核对（V7 同型排查收口）[x]

### 起因
batch994/995 连续发现两处“能力位用错编号”。本轮把 `capabilities.h` 里
**全部** `static constexpr` 协议常量逐一对照官方规范核实，确认是否还有第三处。

### 核对结果（逐组与权威对照）
全部与规范一致，除 batch994/995 已修的两处：
- General extraFlags：0x0001 / 0x0004 / 0x0010 / 0x0400 —— 已修（995）。
- Surface Commands cmdFlags：0x0002 / 0x0010 / 0x0040 —— 已修（994）。
- Order orderFlags：NEGOTIATEORDERSUPPORT 0x0002、ZEROBOUNDSDELTASUPPORT 0x0008、
  COLORINDEXSUPPORT 0x0020（本文件未定义）、SOLIDPATTERNBRUSHONLY 0x0040 —— 正确。
- orderSupportExFlags：CACHE_BITMAP_REV3 0x0002 —— 正确。
- Input inputFlags：SCANCODES 0x0001、MOUSEX 0x0004、FASTPATH_INPUT 0x0008、
  UNICODE 0x0010、FASTPATH_INPUT2 0x0020、MOUSE_RELATIVE 0x0080、
  MOUSE_HWHEEL 0x0100、QOE_TIMESTAMPS 0x0200 —— 全部正确。
- BitmapCacheRev2 CacheFlags：PERSISTENT_KEYS 0x0001、ALLOW_WAITING_LIST 0x0002 —— 正确。
- Font fontSupportFlags：FONTSUPPORT_FONTLIST 0x0001 —— 正确。
- GlyphSupportLevel：0x0000..0x0003 —— 正确（本客户端宣告 0，即不缓存字形）。
- LargePointer：96x96 0x0001 —— 正确（未宣告 384x384 0x0002）。
- Sound：SOUND_BEEPS_FLAG 0x0001 —— 正确。
- 位图压缩类型 kNoComp/kComprSc/kComprCs8k：0/1/2 —— 正确。
- IME 组（0x00000001..0x00000080）：未逐位核对，不影响渲染路径。**未验证**。

### 另一项发现（未修改，仅记录）
- 客户端未宣告 `NO_BITMAP_COMPRESSION_HDR`（0x0400），而 `graphics.cpp:955`
  已实现"标志置位则跳过 8 字节 Compressed Data Header"的解析分支。
- 不宣告是**安全的**（服务端会保留该头，解析走另一分支，结果相同），
  只是每块多 8 字节。属于带宽微优化，不是缺陷，本轮不动。

### 帧边界管线已有测试覆盖（复核，非新增）
`test_graphics.cpp:7828-7903` 覆盖 BEGIN/END 与 FIRST/LAST 两种动作、
重开帧时自动 CloseFrame 并发布、END 早于 BEGIN 时拒绝并计数。
所以 batch994 的“协议边界优先”有可靠的底层支撑。

### 结论
`capabilities.h` 的常量核对完毕，无第三处编号错误。


## Batch997：Surface Commands 帧从不回 ACK，服务器只能整体降速 [x]

### 起因
batch994/995 修好能力位后，逐项核对“宣告了某个能力就必须履行对应义务”。
Surface Commands 的 Frame Marker END 有强制义务：[MS-RDPRFX] 2.2.3.1 规定
客户端在呈现该帧后**必须**发送 TS_FRAME_ACKNOWLEDGE_PDU。

### 根因（定位行 → 原因 → 原意图 → 错误假设 → 防再犯）
- 定位：`src/client/graphics.cpp:992-997` 解析 END 后只调用 `CloseFrame()`，
  丢弃 `frameId`；全仓库 grep `FrameAcknowledge` 只命中 RDPGFX 管线
  （`rdpgfx_client.cpp:215`，由 `RTSC_ENABLE_GFX` 启用的另一条路径），
  慢路径 Surface Commands 完全没有 ACK。
- 原因：实现了帧的**接收**语义（合并 dirty、延迟发布），没实现帧的**应答**语义。
- 后果（规范原文）：服务器的 ACK 窗口机制无法工作，只能“slows down its frame
  rate (or stops completely)”。用户可感知为拖动窗口时整体卡顿/掉帧。
- 错误假设：以为“帧边界”只是客户端内部的重绘节流问题，与服务器节流无关。
- 防再犯：宣告一个能力集后，必须逐条核对规范中该能力带来的**双向义务**。

### 修复
1. `ShareDataPduType::kFrameAcknowledge = 0x38`（PDUTYPE2_FRAME_ACKNOWLEDGE）。
2. `BuildFrameAcknowledgePdu(pdu_source, share_id, frame_id)`：18 字节 share
   data header + 4 字节 frameID。
3. `ConnectionDriver::share_id()`：从 Demand Active 保存的 shareId 暴露出来。
4. `GraphicsPipeline`：`CloseFrame` 成功时记录 `last_completed_frame_id_`，
   新增 `last_completed_frame_id()` / `TakeCompletedFrameId()`（取走即清空，
   保证一帧只确认一次）。
5. `Client::SendFrameAcknowledge(transport, frame_id, error)`：shareId 为 0
   时安全返回（无活动 share，服务器无从匹配）。
6. `FrameAcknowledgeCapabilitySet`（8 字节，maxUnacknowledgedFrameCount 默认 2）
   并在 `BuildDefaultClientCapabilities` 中宣告。
7. 主循环：每帧呈现后取走 id 并 ACK；失败打印 `frame acknowledge failed`。

### 验证
- 红证 `frame_acknowledge_pdu_carries_the_frame_id`（协议字节：wire[14]==0x38，
  尾部 4 字节小端 frameID）。
- 红证 `frame_acknowledge_pdu_accepts_the_ack_all_id`（0xFFFFFFFF）。
- 红证 `graphics_frame_marker_keeps_the_frame_id_for_acknowledgement`
  （BEGIN 不产生 id、END 产生、取走即清、后续帧覆盖、无 BEGIN 的 END 不产生）。
- 红证 `default_client_set_advertises_frame_acknowledge`（能力集存在、8 字节、
  计数非 0、与 Surface Commands 并存）。
- 变异：枚举值改 0x39 → 1 红；`TakeCompletedFrameId` 不清空 → 1 红；
  移除能力集宣告 → 1 红。均已恢复。
- 端到端（合成服务端，不发 Frame Marker）：`dirty 1920x1080 calls 1` 无回归，
  无 `frame acknowledge failed`，`out_bytes=0`（无 id 可确认，正确）。
- C0：`ball.ps1` exit=0；`ctest -j 8` 117/117；
  graphics 191/8114、finalization 23/108、capabilities 65/433。

### 未验证
- 真实 Windows 主机上服务器是否因此提高帧率窗口。需要真机抓包确认
  TS_FRAME_ACKNOWLEDGE_PDU 与后续帧间隔的关系。
- `maxUnacknowledgedFrameCount = 2` 是保守提示值，最优值需实测。


## Batch998：Frame Marker 动作值全错，ACK 在真机上是死代码 [x]

### 起因
batch997 补齐了 TS_FRAME_ACKNOWLEDGE_PDU 的构造与调用点，但那是建立在"Frame Marker
解析正确"的前提上。BF（从最底层开始复核）要求把这个前提本身验证一遍。

### 根因（定位行 → 原因 → 原意图 → 错误假设 → 防再犯）
- 定位：`include/rtsc/proto/surface.h:46-49`。
- 现值：BEGIN=0x0001、END=0x0002、FIRST=0x0003、LAST=0x0004。
- 规范 [MS-RDPBCGR] 2.2.9.2.3 表格：SURFACECMD_FRAMEACTION_BEGIN=**0x0000**、
  SURFACECMD_FRAMEACTION_END=**0x0001**；**没有 FIRST/LAST**。0x0002/0x0003 是
  TS_SURFCMD 的空洞（surface.h:22 自己就写着），0x0004 是 Frame Marker 的命令类型。
- 真机后果链：BEGIN=0x0000 → 落入 `else` → `++frame_marker_reject_count_`；
  END=0x0001 → 被当成 BEGIN → `OpenFrame()`。帧从此永远开着，
  `PublishDirtyRect` 永不执行，画面冻结；`last_completed_frame_id_` 永不赋值，
  ACK 永不发出。**比 batch997 之前更坏**：以前只是不 ACK，现在连画面都不更新。
- 错误假设：注释里写着 `[MS-RDPBCGR] 2.2.9.2.1` 就以为值核对过。条款号存在只
  证明有人查过章节，不证明抄对了值。
- 防再犯：协议常量逐值对照原文表格；注释里的条款号不能作为值正确的证据。

### 附带根因（同一轮发现）
- **单槽 id**：一次 PumpDrain 可完成多帧，`last_completed_frame_id_` 被静默覆盖，
  中间帧永不 ACK，服务器窗口永不满→永不放宽（规范原文 "slows down its frame rate
  (or stops completely)" 的成因）。改为 `std::deque<uint32_t>`，容量 8（与能力集
  提示一致），溢出丢最旧并置 `frame_ack_overflow_`，由前端补发一次 0xFFFFFFFF。
- **ACK 排空挂错条件**：原实现嵌在 `may_present && (view_dirty || dirty())` 内。
  零像素帧（只有 BEGIN/END、无 surface bits）CloseFrame 时 accumulated 为空、
  PublishDirtyRect 不发布，`dirty()` 恒 false，渲染门控永不触发，该 id 永远欠着。
  这是**端到端跑起来后才发现的**，单测与 batch997 的端到端都发现不了（合成服务端
  根本不发 Frame Marker）。
- 修复：抽出 `drain_frame_acks` lambda，渲染后与"无 dirty"两条路径都排空。

### 实施
1. `surface.h`：`SurfaceFrameAction` 收敛为 BEGIN=0x0000 / END=0x0001，删除
   FIRST/LAST，注释写明为什么不存在。
2. `graphics.cpp` `ApplySurfaceCommands`：分支改为直接比较
   `kFrameActionBegin` / `kFrameActionEnd` / else 计 reject。
3. `graphics.h`：`pending_frame_acks_`（deque）+ `frame_ack_overflow_` +
   `PushCompletedFrameId` / `TakeCompletedFrameId` / `pending_frame_ack_count` /
   `ClearFrameAckOverflow`；容量 `kPendingFrameAckCapacity = 8`。
   `last_completed_frame_id()` 改为返回队首。
4. `main.cpp`：`drain_frame_acks` lambda + 渲染后排空 + 无 dirty 时排空。

### 验证
- 红证（首跑 3 红 12 处失败）：
  - `graphics_frame_marker_actions_match_the_wire_values`：用**字面 0x0000/0x0001**
    构造，不经枚举。红证报 got 0/1 证明真机路径确实断裂。
  - `graphics_frame_marker_rejects_unassigned_actions`：0x0002/0x0003/0x0004/0xFFFF
    全部必须拒绝。
  - `graphics_frame_acknowledgements_keep_every_completed_frame`：三帧→按序取回
    11/12/13→排空为 0。红证报 got 2, want 3，证明单槽丢帧真实存在。
  - `gui_acknowledges_a_frame_that_changed_no_pixels`（源码接线）。
- 删除 `graphics_frame_first_and_last_act_as_boundaries`（错误前提），
  `graphics_frame_marker_keeps_the_frame_id_for_acknowledgement` 内两处
  FIRST/LAST 改为 BEGIN/END。
- 变异：枚举改回 0x0001/0x0002 → 2 红 10 处；容量 8→1 → 1 红 3 处；
  Push 不 push → 3 红 7 处；idle 排空改空语句 → 1 红。全部恢复并复验全绿。
- C0：`ball.ps1` exit=0（126/126）；`ctest -j 8` 117/117；
  graphics 193/8150、ui 163/989。
- 端到端（合成服务端不发 Frame Marker，640x480）：frames_rendered=8、
  outbound=0、inbound=11.1MB、无 "frame acknowledge failed"、fps 394 loop。
- 行尾：变异脚本 WriteAllText 把 5 个文件改成 LF，已全部转回 CRLF 并逐文件核对
  （graphics.h 887/0、surface.h 68/0、graphics.cpp 3350/0、
  test_graphics.cpp 8089/0、main.cpp 5444/0、test_ui.cpp 5600/0）。

### 未验证
- 真机上服务器是否因此提高帧率窗口（需可达 Windows RDP 主机抓包）。
- 容量 8 与 `maxUnacknowledgedFrameCount=2` 的最优取值。
- TS_FRAME_ACKNOWLEDGE_PDU 在加密会话中的实际发送：合成服务端不发标记，
  此路径零命中。

### 累计（batch993-998）撕裂链路五环
能力位错误（收不到帧边界）→ 帧边界未利用（呈现半帧）→ 单次静默不是边界 →
帧不回 ACK（服务器降速）→ **帧动作值全错（帧永不关闭）**。


## Batch999：D2D 用物理像素当 DIP，非 96 DPI 下整幅放大并裁切 [x]

### 起因
用户抱怨"各种变形"。前几轮已核对 fit 宽高比（5 条测试）、DPI 感知
（`SetProcessDpiAwarenessContext(PER_MONITOR_AWARE_V2)`，main.cpp:652）、
缩放几何（view.cpp ComputeViewTransform）。这些都正确，所以继续往渲染器内部查。

### 根因（定位行 → 原因 → 原意图 → 错误假设 → 防再犯）
- 定位：`src/ui/window_win32_d2d.cpp:113-142` `CreateDeviceResources()`。
  `D2D1::HwndRenderTargetProperties(hwnd_, D2D1::SizeU(width_, height_), ...)`
  与 `DrawFrame` 的 `RectF(0,0,width_,height_)` 都是 **DIP** 单位，
  而 `width_/height_` 是 Surface 的**物理像素**数。
- target 从未调用 `SetDpi`，按 MS Learn 默认取 factory 读到的系统 DPI。
- 120 DPI（125%）下每个 DIP = 1.25 物理像素 → 画面放大 1.25 倍，
  右/下各被客户区裁掉四分之一。150% 更严重（1.5 倍）。
- 错误假设：`PER_MONITOR_AWARE_V2` 让窗口拿到真实物理像素尺寸，就以为整条
  渲染链都在物理像素空间。实际上它只影响窗口/WM_SIZE，**D2D 仍工作在 DIP**。
- 防再犯："DPI 已处理"必须分层核查：进程感知（拿物理像素）与渲染坐标单位
  （DIP vs 像素）是两件事。

### 修复
`CreateDeviceResources()` 建立 target 后立即
`target_->SetDpi(96.0f, 96.0f)`，使 1 DIP == 1 像素，与 Surface/客户区/协议
坐标的物理像素契约一致。位图侧 `BitmapProperties` 本已 `dpiX/dpiY = 96.0f`。
`Resize()` 走 `target_->Resize`（不改 DPI）；device loss 重建走同一个
`CreateDeviceResources`，恢复路径因此也带上这一句（V7 高危区已核）。

### 验证
- 红证 `win32_d2d_target_dpi_is_pinned_to_96`：源码级断言
  （全文件有 `SetDpi(96.0f, 96.0f)`、`CreateDeviceResources` 函数体内有、
  位图 dpi 为 96 而非 0）。首跑 2 处失败。
- 变异：删掉 `SetDpi` 调用 → 2 处红；恢复 → 全绿。
- C0：`ball.ps1` exit=0（30/30）；`ctest -j 8` 117/117；ui 164/996。
- 端到端 1920x1080：frames=8、present 0.46→0.23 ms、
  `non_black_pixels=2073572/2073600`、`distinct_colours=65537`
  （梯度图案完整，无裁剪/放大），无回归。

### 未验证
- 125%/150% DPI 真机目视。合成服务端跑在 96 DPI，且默认渲染器是 GDI
  （`RTSC_RENDER` 未设 → kGdi），端到端走不到 D2D 分支。
- GDI 路径无此缺陷（WM_PAINT + BitBlt 全物理像素），但 GDI 也是默认路径，
  所以若用户看到变形且未设 `RTSC_RENDER=d2d`，病因在别处。

### 下一阶段
- 若默认 GDI 路径也变形，方向转为 `view.cpp` 的 fit 几何与 `RenderTo` 的
  dst/source 坐标系（已有测试，需按其失败模式重新审视）。
- 仍需用户指名具体界面与期望外观。


## Batch1000：系统菜单混用原生与自绘，一半条目不可读 [x]

### 起因
用户提供截图并指出"菜单颜色严重有问题。风格就有问题不对头。"截图显示标题栏右键
菜单里：还原(R)/移动(M)/大小(S)/最小化(N)/最大化(X)/帮助(H)/关闭(C) 是暗色字压
深底，而同一弹窗里的 全屏(F)/智能调整大小(A)/重定向智能卡(D) 是亮白字。

### 根因（定位行 → 原因 → 原意图 → 错误假设 → 防再犯）
- 定位：`src/ui/window_win32.cpp` `BuildSystemMenu()`（原 1472 行起）与
  `ApplyMenuTheme()`（1385 行起）。
- 系统菜单由 `GetSystemMenu(hwnd, FALSE)` 返回，Windows 预先填入
  还原/移动/大小/最小化/最大化 等**原生** MF_STRING 项。
- 本客户端又用 `AppendMenuW(sys, MF_STRING, ...)` 追加 帮助(H)、关闭(C)（同样原生），
  用 `AppendOwnedItem`（MF_OWNERDRAW）追加 查看 块。
- `ApplyMenuTheme(sys)` 用 `MIM_BACKGROUND` 把弹窗背景强制为 #1E1F24。
  原生项的前景色仍是 `COLOR_MENUTEXT`（本机浅色主题下为黑），黑压 #1E1F24
  对比度约 1.3:1；自绘项固定 #F5F5F5 正常。
- 错误假设：以为菜单栏（GetMenu）全部自绘，就代表所有菜单都统一。
  两者是不同的 HMENU。
- 防再犯：给容器强制背景色后，必须同时接管该容器内**所有**条目的前景色；
  修一个容器后必须枚举同型容器（V7）。

### 修复
新增 `MakeNativeItemsOwnerDrawn(HMENU)`：按位置遍历全部非分隔、非子菜单项，
读取 id/文本/状态，用 `ModifyMenuW(MF_BYPOSITION | MF_OWNERDRAW | MF_STRING)`
就地改写为自绘项，保留 MF_GRAYED / MF_DISABLED / MF_CHECKED。
在 `BuildSystemMenu()` 末尾、`ApplyMenuTheme(sys)` 之前调用。
用 MF_BYPOSITION 而非 MF_BYCOMMAND：标准项 id（SC_RESTORE 0xF120 等）是系统保留值，
与自定义 kMenu* id 混在同一 HMENU，按命令 id 定位易改错。

### 验证
- 红证 `gui_system_menu_has_no_native_drawn_items`：真实窗口取
  `GetSystemMenu(hwnd, FALSE)`，统计 MFT_OWNERDRAW 与非自绘非分隔项。
  首跑 `native_items == 0 (got 7, want 0)` —— 7 个原生项与截图完全对应。
- 变异：删掉 `MakeNativeItemsOwnerDrawn(sys);` → 1 红；恢复 → 全绿。
- 目视复验（重启后右键标题栏截图 + 像素测量）：14 个非分隔项的行带内最亮像素
  187–255（浅色文字），背景统一 #1E1F24。修复前原生项同一测量最亮仅约 42。
- C0：`ball.ps1` exit=0（26/26）；`ctest -j 8` 117/117；ui 165/998。

### 采样陷阱（本轮亲历）
首次用固定 y 单点采样读到 34–78，误判"修复后文字仍暗"。字体抗锯齿使固定 y
常落在字缘或字间空隙。改为"该行带内最亮像素"后读到 187–255 才正确。
采样口径错会得出与事实相反的结论。

### 未验证
- 深色主题（AppsUseLightTheme=0）与高对比度模式下的表现。
- 系统菜单里的标准项改写后，SC_* 命令是否仍能正确触发（命令 id 保留，理论上
  不变，未逐项点击验证）。


## Batch1001：菜单项把系统的勾选列宽度付了两次 [x]

### 起因
batch1000 修好系统菜单配色后，1:1 像素测量发现菜单栏版面过宽：
连接(C) 与 查看(V) 之间有 72px 空隙，而字形仅 49px。

### 根因（定位行 → 原因 → 原意图 → 错误假设 → 防再犯）
- 定位：`src/ui/window_win32.cpp` `MeasureOwnedItem()`（原 1470 行）与
  `DrawOwnedItem()`（原 1487 行）。
- `MeasureOwnedItem` 报 `itemWidth = sz.cx + ScaleForDpi(40)`。
- 但 Windows 在 WM_MEASUREITEM 返回之后，还会给 owner-draw 项**自动加上**
  `GetSystemMetrics(SM_CXMENUCHECK)`（本机实测 17px），为勾选标记预留列。
- 于是每个菜单项多出 17px，菜单栏项宽 120px 而字形 49px。
- `DrawOwnedItem` 用**另一个独立常量** `ScaleForDpi(26)` 做左缩进，
  与测量值没有共享来源，两者会持续漂移。
- 错误假设：以为 `MEASUREITEMSTRUCT.itemWidth` 就是最终宽度。
- 防再犯："我设的尺寸与显示不一致"时，先查平台在中间插入了什么
  （系统度量、隐式 padding、DPI 换算）。

### 修复
- 新增 `SystemCheckWidth()`（读 SM_CXMENUCHECK，失败回落 0）。
- 新增 `LabelInset(dpi)` = `SystemCheckWidth() + ScaleForDpi(6, dpi)`，
  作为"条目左边缘到文字"的唯一度量。
- 测量：`width = sz.cx + LabelInset(dpi) + ScaleForDpi(14) - SystemCheckWidth()`
  = 字宽 + 一个左边距 + 一个右边距，不再叠加系统那 17px。
- 绘制：`text_rect.left += LabelInset(dpi)`；勾选标记画在系统预留列内
  （`tick.right = text_rect.left`，`tick.left` 不额外缩进）。
- 度量与绘制共用 `LabelInset`，杜绝两个常量漂移。

### 验证
- 红证 `gui_owner_draw_does_not_double_count_the_system_check_width`：
  断言测量与绘制都经由同一度量（LabelInset/SystemCheckWidth），且存在
  `static int LabelInset(`。首跑 2 处失败。
- 变异：绘制缩进改回 `ScaleForDpi(26, dpi)` → 2 处红；恢复 → 全绿。
  （另一变异改测量会触发 C4189 编译失败，同样证明该路径被覆盖。）
- 目视复验（1:1 窗口截图 + 像素分组）：菜单栏文字分组 29..77 / 129..177 /
  229..277，项间空隙 52px（修复前 72px），项宽 100px（修复前 120px）。
- C0：`ball.ps1` exit=0（26/26）；`ctest -j 8` 117/117；ui 166/1007。

### 排误（本轮两次误判，均已纠正）
1. 用 `action=screen` 的 0.625 缩放截图判读字体，13px 中文字被压到 8px，
   误以为"文字发虚/颜色偏暗"；1:1 像素测量显示对比度 35:1 以上。
2. 用 `/debug` 的 `resize` 把窗口改成 1000x500 后截图，看到"上半部 fit、
   下半部满宽"的两段几何，误判为渲染缺陷；实际是调试注入造成的旧帧残留。

### 未验证
- 深色主题 / 高对比度模式。
- 125%/150% DPI 下的菜单几何（LabelInset 已按 DPI 缩放，未目视）。

### 下一阶段
- 菜单栏与标题栏之间的纯色空白带（y=30..45 无分隔线）。
- 全屏连接条（顶部按钮条）的几何与配色。


## Batch1002：顶部菜单栏的缩放标签和勾选不跟随状态 [x]

### 起因
batch1001 修好菜单项宽度后，用 1:1 截图检查菜单栏，发现两个可复现的症状：
- `state.zoom` 为 1.75，菜单栏「查看」里的缩放项仍显示 `缩放(Z)(100%)`。
- `state.smart_card` 为 true，`重定向智能卡(D)` 左侧的勾选列是空的。

### 根因（定位行 → 原因 → 原意图 → 错误假设 → 防再犯）
- 定位：`src/ui/window_win32.cpp` `AppendViewCommands()`（原 1273 行）与
  `UpdateMenuState()`（原 1566 行）。
- `AppendViewCommands` 被调用**两次**：`BuildMenus()` 建顶部菜单栏，
  `BuildSystemMenu()` 建标题栏系统菜单。
- 函数体里写的是 `zoom_label_ = NewMenuItem(...)`、
  `smart_sizing_item_ = AppendOwnedItem(...)` —— **赋值**，不是追加。
- 因此第二次调用（系统菜单）把第一次（菜单栏）的指针全部覆盖掉。
  `UpdateMenuState` 只认这些单指针，于是只更新了系统菜单那份记录，
  菜单栏那份从建好起就再没被改过。
- 原意图：一份状态驱动所有菜单副本。
- 错误假设：以为「菜单项记录」只有一个实例。实际每个 HMENU 各有一份。
- 防再犯：**同一份状态要驱动 N 个容器时，角色必须用集合而不是单指针**；
  写入方用 append，更新方用 for-each。单指针只能跟一个容器。

### 修复
- 五个角色由单指针改为集合：
  `zoom_labels_`、`fullscreen_items_`、`smart_sizing_items_`、
  `smart_card_items_`、`win_key_items_`（均为 `std::vector<MenuItem*>`）。
- `AppendViewCommands`：局部变量 + `push_back`，不再赋值成员。
- `UpdateMenuState`：五个 `for (MenuItem* item : ...)` 循环；
  缩放文本与 Windows 键文本各只构造一次，循环内复用。

### 验证
- 红证 `gui_every_view_menu_copy_tracks_the_live_state`：
  断言 `AppendViewCommands` 使用 `push_back` 且不含单指针赋值，
  `UpdateMenuState` 五个角色都是集合循环。
  首跑 `14 failed checks`，且只此一个测试失败。
- 变异 A：把 `smart_card_items_` 循环换成提前 return → 1 红。
- 变异 B：把 `smart_sizing_items_.push_back` 改回单指针赋值 → 3 红。
  两者命中不同断言，说明结构与行为两条都被锁住。恢复后全绿。
- 端到端（真实窗口 + 合成服务端，1:1 截图）：
  - 注入 cmd6 → `state.zoom=1.75`；菜单栏显示 `缩放(Z)(175%)`。
  - `state.smart_card=true` → `重定向智能卡(D)` 有勾选标记。
  - 系统菜单同样显示 `缩放(Z)(175%)` 与勾选，两份副本都跟随状态。
- C0：`ball.ps1` exit=0（26/26）；`ctest -j 8` 117/117；ui 167/1027。

### 排误（本轮，已纠正）
用 `Get-Content -Raw` 读 `tests/test_ui.cpp` 再 `WriteAllText` 写回，
把 UTF-8 中文全部按 GBK 解码损坏。`git status` 立即暴露，
从备份 `test_ui.cpp.20261207_083303` 恢复并核对字节一致后重做。
**教训：改含非 ASCII 的文件只能用带显式编码的字节级读写，
禁止 `Get-Content -Raw` + `WriteAllText` 组合。**

### 另一个排误
恢复变异后 ninja 报 "no work to do"：`Copy-Item` 保留了旧时间戳，
比变异后的 .obj 还早，增量构建直接复用变异体。必须显式
`(Get-Item $f).LastWriteTime = Get-Date` 强制重编，否则会拿变异体当基线。

### 未验证
- 深色主题 / 高对比度模式下的勾选标记可见性。
- 125%/150% DPI 下勾选标记与文字的间距（几何已按 DPI 缩放，未目视）。
- 缩放预设子菜单（13 档）的勾选跟随：同一集合机制覆盖，未逐档截图。

### 下一阶段
- 全屏连接条（顶部按钮条）的几何与配色。
- 菜单栏与标题栏之间的空白带（y=30..45 无分隔线）。


## Batch1003：连接条悬停态让图标更难看清 [x]

### 起因
处理「又丑又难看」时，把连接条的 4 个悬停态按钮逐个实机点亮，计算配色对比度。
结果：按钮在鼠标悬停时**图标反而更模糊**。

### 根因（定位行 → 原因 → 原意图 → 错误假设 → 防再犯）
- 定位：`src/ui/window_win32.cpp` `bar_button_hover_ = CreateSolidBrush(RGB(0x8C,
  0x8C, 0x8C))`（原 279 行）与字形色 `SetTextColor(dc, RGB(235, 235, 235))`
  （1834 行）。
- 静止底板 #2A2A2A，字形 #EBEBEB，对比度 **12.04:1**（清晰）。
- 悬停底板 #8C8C8C，同一字形，对比度 **2.82:1** —— 低于 WCAG 1.4.11
  非文本 UI 的 3:1 下限。即悬停让图标更难看清，与悬停反馈的目的相反。
- 原意图：让「悬停」与「静止」可区分（WCAG 要求状态变化 3:1）。
- 错误假设：以为「底板与底板对比度 ≥3:1」就等于悬停态合格。此前的测试
  `window_win32_connection_bar_has_hover_feedback` 只断言底板之间的
  4.27:1，从未计算字形压在新底板上的对比度。
- 防再犯：给控件加悬停配色时，必须同时检查 **前景色在新背景上** 的对比度；
  两个背景之间的对比度只是必要条件，不是充分条件。

### 修复
`bar_button_hover_` 由 `#8C8C8C` 改为 `#828282`。该值是逐值搜索得出的：
- 字形 #EBEBEB on #828282 = **3.22:1**（≥3:1）
- 悬停 vs 静止底板 = **3.74:1**（≥3:1）
两约束同时满足的最亮值；再亮一档（#8C8C8C）字形对比度就跌破 3:1。

### 验证
- 红证（新增断言，接在既有断言之后）：解析 `SetTextColor(dc, RGB(` 得到字形色，
  分别计算字形在静止底板与悬停底板上的对比度，两者都必须 ≥3.0。
  首跑 1 处失败。
- 首次实现被自己判定为**假绿**：`rest`/`hover` 这对变量在上游用三元表达式
  做了归一化（`lc > lh ? lc : lh`），它对称、丢失了「哪个是悬停」的信息。
  我最初拿它当悬停底板去比字形，实际比的是静止底板（12.04:1），必然通过。
  改为直接对 `lh`（悬停）与 `lc`（静止）各算一次，才得到真实的红。
- 变异 A：悬停色改回 `#8C8C8C` → 1 红（glyph_on_hover 3.22→2.82）。
- 变异 B：静止色改成 `#9E9E9E` → 2 红（glyph_on_rest 与底板间对比同时破）。
  两组命中不同断言。恢复后全绿。
- 端到端（真实窗口 2560x1440，全屏，1:1 截屏）：静止底板实测 (42,42,42)，
  悬停 minimize 底板实测 **(130,130,130)**，该按钮字形带内最亮 **235**。
  与设计值一致。
- C0：`ball.ps1` exit=0（26/26）；`ctest -j 8` 117/117；ui 167/1030。

### 本轮排除的两个假线索（已核实非缺陷）
1. `kCmdToggleSmartSizing`(15) 疑似无消费点：实际在
   `src/client/view.cpp:470` 与 `kCmdFit` 一起处理，`main.cpp` 的 grep
   只搜了 `rtsc::ui::kCmd*` 前缀，漏掉 view.cpp 里的 using 声明。
2. 菜单字形高度 15px vs 标题栏 11px：`DEFAULT_GUI_FONT` 是 12pt 宋体，
   菜单用词号更大是 Windows 默认行为，不是缺陷。

### 未验证
- 深色主题 / 高对比度模式下的悬停配色。
- 125%/150% DPI 下悬停底板的实际呈现（几何与颜色都不随 DPI 变，未目视）。


## Batch1004：菜单选中行几乎看不见（1.22:1）[x]

### 起因
处理「又丑又难看」，核查菜单在指针滑过时的反馈。发现指针下那一行与其余十余行
**在视觉上无法区分**。

### 根因（定位行 → 原因 → 原意图 → 错误假设 → 防再犯）
- 定位：`src/ui/window_win32.cpp` `MenuHot()`（原 1384 行）与
  `DrawOwnedItem` 的 `selected ? MenuHot() : MenuSurface()`（1534 行）。
- 静止底板 `#1E1F24`，选中底板 `#2C2E36`，两者对比度 **1.22:1**。
- WCAG 1.4.11 对非文本控件状态变化要求 **3:1**；1.22:1 肉眼几乎不可见。
- 原意图：让指针所在行有可见高亮。
- 错误假设：以为「比底色亮一点」就够。实际 #2C2E36 只比 #1E1F24 亮 14/255，
  在暗色面板上根本不构成可见状态。
- 防再犯：给「状态变化」选色必须按 WCAG 3:1 反解亮度下限，
  不能凭「看起来深一点」决定。

### 修复
`MenuHot()` 由 `#2C2E36` 改为 `#666E80`。该值由约束区间反解得出：
- 状态变化需 3:1 → 亮度 ≥ 0.1415
- 文字 `#F5F5F5` 压在其上需 4.5:1 → 亮度 ≤ 0.1640
可行带极窄（0.1415..0.1640），`#666E80`（亮度 0.15535）落在带内：
状态变化 **3.22:1**，文字 **4.69:1**，两者同时达标。

### 验证
- 红证 `gui_menu_selected_row_is_distinguishable_and_keeps_its_label`：
  从源码解析 MenuSurface/MenuHot/MenuText 三个常量，断言
  ① 状态变化 ≥3:1 ② 标签在选中底板上 ≥4.5:1 ③ 选中底板亮度 < 标签亮度。
  首跑 1 处失败。
- 变异 A：选中色改回 `#2C2E36` → 命中 `test_ui.cpp:2495 state_change >= 3.0`。
- 变异 B：选中色改为 `#8A8C94`（够亮但压不住文字）→ 命中
  `test_ui.cpp:2500 label_on_hot >= 4.5`。
  两组命中**不同断言**，证明「状态可见」与「标签可读」两条都被锁住。
- 端到端（真实窗口，1:1 截屏）：悬停行实测 **(102,110,128)** = `#666E80`，
  未悬停行 (30,31,36) = `#1E1F24`，与设计值逐位一致。
- C0：`ball.ps1` exit=0（26/26）；`ctest -j 8` 117/117；ui 168/1036。

### 排误（本轮）
`ball.ps1` 首次报 `LNK1104: 无法打开文件 rtsc_gui.exe`，同时 ctest 仍 117/117。
这不是代码错误：上一次会话残留的 GUI 进程占着可执行文件。按已知三步处理后
（Stop-Process → Remove-Item → 重建）exit=0。**教训：ctest 通过不能证明
构建成功；两者必须分别取证，否则会把「链接被占用」误读成「构建正常」。**

### 未验证
- 深色主题 / 高对比度模式下的选中行。
- 125%/150% DPI 下选中行的呈现（颜色不随 DPI 变，未目视）。
- 键盘导航（方向键）移动选中项时的重绘：本轮用鼠标悬停验证，
  键盘路径未单独取证。


## Batch1005：raw 32bpp 解码走了两遍全帧拷贝 [x]

### 起因
处理「UI 性能问题」。用真实会话测空闲开销：CPU 3.07%、每帧解码 24.6ms、
服务端 1fps 推 3.9MB/s。再查解码器本身。

### 根因（定位行 → 原因 → 原意图 → 错误假设 → 防再犯）
- 定位：`src/proto/bitmap.cpp` `DecodeRawBitmap()`（原 135-141 行）。
- 32bpp 未压缩位图是帧路径的主力（服务端 `BuildBitmapBand` 写
  `bitsPerPixel=32, flags=0`）。它却走通用路径：
  1. 先把整条带 `memcpy` 进一个**新建的**紧凑暂存 `std::vector`；
  2. 再交给 `ConvertToRgba` **逐像素** `switch` 转换。
- 结果：一帧 8.29MB 被完整写两遍，而实际只需要 B/R 互换。
- 基准实测（1920x1080，`rtsc_bench`）：**5.128ms**，仅 1617 MB/s。
- 原意图：复用通用转换器，少写代码。
- 错误假设：以为「能解码」就等于「够快」。32bpp 是最热路径，
  通用路径的两次全量写在这里是纯浪费。
- 防再犯：**热路径必须按输入形态分支**。凡「先规整再转换」的两段式，
  都要问：这一步能否与该形态的转换融合成一趟？

### 修复
在 `DecodeRawBitmap` 里为「32bpp 且无行填充」加一条融合快路径：
一趟循环内完成 BGRA→RGBA 交换 + 自底向上翻行，用 32 位掩码
（`(v & 0xFF00FF00) | ((v & 0xFF) << 16) | ((v >> 16) & 0xFF)`）
一次处理一个像素，不做暂存拷贝。其余位深仍走通用路径。

### 验证
- 红证 `raw_32bpp_decode_stays_within_the_throughput_budget`：
  1920x1080 重复解码 9 次取中位数，断言 < 4.0ms（旧实现 ~5.1ms）。
  首跑 **4.033ms 失败**，确认缺陷存在。
- 附加红证 `raw_32bpp_full_hd_keeps_the_bottom_up_flip`：
  在 1920x1080 上校验首/末行两端的角像素，防止快路径漏掉翻行。
- 变异 A：把快路径条件改成 `if (false)` → 命中 `median < 4.0`（4.691ms）。
- 变异 B：`rgba = v | 0xFF000000`（不交换 B/R）→ 命中 5 处颜色断言
  （含 `test_bitmap.cpp:298-300` 的通道值）。
- 变异 C：翻行下标改成 `y` → 命中 5 处断言（含 4 处既有 Hex 断言）。
  三组变异命中不同断言。
- 基准复测（`rtsc_bench`，1920x1080）：**1.515ms**，5474 MB/s，
  即 **3.4 倍**加速。
- C0：`ball.ps1` exit=0（26/26）；`ctest -j 8` 117/117；bitmap 22/79。

### 同一轮做的第二处优化（有效但非瓶颈）
`GraphicsPipeline` 新增 `decoded_scratch_` 成员，`ApplyBitmapRect` 改为复用，
避免每矩形分配 `DecodedBitmap`。端到端实测每帧解码 24.74→24.24ms（**约 2%**），
效果有限——见下「未达预期」。
graphics 193/8150 全绿。

### 未达预期（如实记录，未解决）
端到端合成会话里，每帧解码仍约 24ms。逐层测量后的结论：
- 单行 1024x1 解码实测 **0.148µs**（独立探针），而端到端每次约 91µs，
  相差 615 倍 → **瓶颈不在解码器**。
- 该服务端把每帧切成 **768 个单行矩形**（MCS 16383 字节上限），
  每帧 266 次 `pump_data_calls`，每次都要：
  ① TLS 解密约 16KB（每帧共 4.2MB）；② `ReceivePdu` 构造
  `vector<vector<uint8_t>>` 并把 `plain_buf_` 整体前移。
- 因此本轮的两处优化只覆盖了整条链路的一小部分。**真正的瓶颈是
  每 PDU 的 TLS 解密与缓冲搬移**，尚未修复。
- 这解释了为什么 4.03ms→1.33ms 的基准改进在端到端里几乎看不到。

### 排误（本轮）
- 先用「空闲 6.1% CPU」推断是轮询自旋，做实验把 `kReadTimeoutMs` 从 2 改 16，
  CPU 只降到 3.59% 且循环数从 402/s 降到 58/s —— 证明 CPU 与轮询次数无关，
  假设被证伪。**教训：CPU 高不等于自旋；必须先把 CPU 归因到具体函数。**
- 又怀疑是 `DecodedBitmap` 每矩形分配，改完只快 2%，同样被实测否证。
- 两次错误假设都靠**独立探针/受控实验**推翻，而不是靠读代码说服自己。

## Batch1006：客户端只能靠猜帧边界（撕裂的结构性根因）

### 起因
处理「连接远程桌面后拖动里面的窗口，屏幕撕裂」。前几轮修的是呈现门控
（batch993）与帧门控，但这些都是**客户端侧的补救**。本轮查服务端到底有没有
发帧边界。

### 根因（定位 → 原因 → 原意图 → 错误假设 → 防再犯）
- 定位：`src/server/server.cpp` `BuildServerCapabilities()`（原 461-510 行）。
- 该函数构造 Demand Active 的全部能力集，**唯独没有 Surface Commands**
  （`kSurfaceCommands = 0x001C`）。服务端因此从不发 Frame Marker。
- 后果链：客户端 `GraphicsPipeline::OpenFrame/CloseFrame` 永远收不到 BEGIN/END
  → `frames_completed()` 始终为 0 → `main.cpp` 的 `protocol_framed` 恒 false
  → 只能退回 `idle_drain_streak >= 2` 的**双静默猜测**。
- 双静默本质上是一个时序赌注：服务端一帧拆成 538 个 PDU（1080p 实测），
  中间任何一次 socket 短暂枯竭都会被误判为「帧结束」，于是上半屏是新帧、
  下半屏是旧帧 —— 这正是用户描述的「没有垂直同步的撕裂」。
- 原意图：以为那就是协议能力所限。
- 错误假设：**上一轮把「TLS 解密」写成瓶颈**。实测推翻：`--no-enhanced` 走的是
  Standard RDP Security（RC4），根本没有 TLS；而 TLS 会话每 PDU 仅 21µs
  （累计 15.0ms / 723 次调用），RC4 会话才是 93.5µs（838ms 差值 / 8962 次）。
- 防再犯：**症状在客户端，根因可能在服务端**。断言「边界不存在」之前必须先查
  对端有没有能力发；只在自己这一侧加启发式，永远修不掉对端的缺失。

### 修复
1. `BuildServerCapabilities()` 增加 `proto::SurfaceCommandsCapabilitySet().encode()`，
   宣告 Set Surface Bits + Frame Marker 两个标志位。
2. `DoConnectResponse` 的 Confirm Active 解析里记录客户端是否回显了该能力集
   （`surface_commands_agreed_`）——只有客户端同意，发 Marker 才合法。
3. 新增 `SendFrameMarker(action, frameId)`：构造 fast-path SURFCMDS PDU。
4. `SendFrame()` 在位图循环前后各发一次 BEGIN / END。
5. 新增 `SendRawFastPath()`：fast-path PDU **不是** MCS Send Data，不能套 TPKT；
   它作为完整记录直接交给安全层（TLS 加密整条记录）。
6. 守卫 `framing = surface_commands_agreed_ && secure_`：RC4 与明文（测试夹具）
   会话下 fast-path 无合法编码，整对 Marker 跳过，绝不半发。

### 验证
- 红证 `server_frames_are_bounded_by_frame_markers`（`test_server_security.cpp`）：
  真实 `Client` 连真实 `RdpServer`（TLS），断言
  ① `frames_completed() >= 2` ② `!frame_open()` ③ `frame_marker_reject_count()==0`
  ④ 收集到的 frameId 严格递增且不含 0 / 0xFFFFFFFF。首跑 2 处失败。
- 变异 A：`framing` 恒 false → 命中 `frames_completed() >= 2`（实测 0）。
- 变异 B：END 改成 BEGIN → 命中 `!frame_open()`（帧永远开着）。
- 变异 C：`advance_frame_id()` 不递增 → 首版测试**仍绿**（假测试，V1 第二因：
  断言未覆盖）；改为断言 id 序列严格递增后命中 `ids[i] > ids[i-1]`。
  这条偏差必须记录：只数帧数不验 id，等于放过重放/乱序。
- 端到端（真实 GUI + 服务端，1024x768 TLS）：
  `fast=58/58 fp_parse_fail=0`、`surfcmd_reject=0`、`lossless 1:1 bit-exact`、
  28 帧渲染对应 29 组边界。
- C0：`ball.ps1` exit=0（19/19 链接）；`ctest -j 8` 117/117；
  server 65/729（+1 新测试）；server_security 10/96。

### 排误（本轮，全部靠实测推翻）
- **排误 1**：上一轮断言「真正瓶颈是每 PDU 的 TLS 解密与 plain_buf_ 前移」。
  实测：TLS 会话 `pump_decode_ms=15.0ms / 723 calls = 21µs/PDU`；
  RC4 会话 `838ms / 8962 = 93.5µs/PDU`。`--no-enhanced` 走 RC4，不存在的 TLS
  被我写成了瓶颈。**教训：先确认加密类型，再谈解密开销。**
- **排误 2**：把 fast-path PDU 包进 `SendRawUserData`（MCS Send Data）。
  客户端只按 TPKT/MCS 解析，裸 fast-path 被丢弃。**教训：fast-path 与 slow-path
  是两条独立的线上封装，不能互相承载。**
- **排误 3**：`TS_FP_UPDATE.size` 写成了 `surfcmd.size()+2`。
  `ParseUpdate` 里 `pos` 已越过 2 字节长度字段，再 `assign(data+pos, data+pos+len)`
  就会越界读。实测 `fp_parse_fail=4`、`renders=1`。
  **教训：写长度字段前先读解析器的 offset 序列，不要凭「包含头部」直觉。**
- **排误 4**：`FastPathLength` 我又算成「只算 update 部分」。它从 PDU 起点算起
  （含 action 字节与长度字段本身）。**教训：同一个 PDU 里有三个长度字段
  （action/length、update size、surfcmd 隐含长度），必须逐个核对语义。**
- **排误 5**：首版守卫写成 `!encrypted_`，结果 RC4 关闭加密时不成立。正确判据是
  `secure_`（是否走外部安全层/TLS）。**教训：否定式守卫容易把「没有加密」与
  「有安全层」混为一谈。**

### 未验证
- 真实 Windows 主机（mstsc 对端）是否接受本服务端新增的能力集与 Marker：
  本机 `TermService` 已停止，且启动会踢掉当前会话。合成会话只证明编码正确。
- 客户端在**收到** Marker 后的呈现时序（`may_present` 走 `protocol_ready` 分支）
  已由 batch993 的静态证据覆盖，但未在真实拖动窗口场景下观测。
- 深色主题 / 高对比度、非 96 DPI、`/multimon` 仍无硬件证据。
