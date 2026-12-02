# RTSC 璁″垝锛坧lan.md�?

���� 001�C877 ����ɼ�¼�ѹ鵵�� .opencode/plan-archive.md�����������������δ����

## ��878: #7c authentication level + tls-insecure ����(���)
- [x] main.cpp ���� level<2 -> tls_insecure; BuildSessionRdpFile �� level ����; ���洫 1/3
- [x] ˫���� + ˫�����֤ + clean-first ˫�� 0e0w + ȫ�� 116/116
- ����: #7d / #4(�轻��) / �����֤

## ��879: ���ܿ����涪����(���)
- [x] ȫ�ֶ��������̵�(�������¶��ֶ�); BuildSessionRdpFile �� redirect_smartcards ����; main ��ʵʱ״̬; ����ջ�
- [x] ȫ�� 116/116 + ���� 0e0w
- ����: #4(�轻��) / �����֤

## ��880: ����ʵʱ����ߴ�(���)
- [x] saved_desktop_w/h ȡ client ʵʱֵ; ���� + ����(������)�ջ�; ȫ�� 116/116
- ����: #4(�轻��) / �����֤

## ��881: �Ի��� Tab ���� + ��ʼ����(���)
- [x] IsDialogMessageW ������Ϣѭ��; SetFocus(host_); �����ս� + ���츴��
- [x] ȫ�� 116/116 + ���� 0e0w
- ����: ���������֤(Tab ˳��/�� DPI/����)

## ��882: ���������Է籩 + ��׼�ٺ�(���)
- [x] ����ʧ�ܷ�֧��¼ʧ����; ��׼���Ը�Ϊȡ�����Сֵ + Ԥ�� 12.0
- [x] �б�������(10x ����)��, �ָ�ȫ��; ���ظ���ͨ��; ȫ�� 116/116
- ����: ���������֤ / �·���

## ��883: autoreconnect ���þ�Ĭ�˴�(���)
- [x] break ǰ������ + MessageBox; ������ continue/cliprdr.Poll ����ê��綨; ����� 1; ȫ�� 116/116
- ����: ���������֤ / �·���

## ��884: ����дʧ��֪ͨ(���)
- [x] MessageBoxW ����ʧ�ܷ�֧; ���������ս�Ϊ 'MessageBoxW('; ȫ�� 116/116
- ����: ���������֤ / �·���

## ��885: ������ж����¼�(���)
- [x] consumed ���� + erase ֻɾ�ѷ���; ʧ�ܷ�֧�� printf; ��ѭ�� 17 ����ȫö��; ȫ�� 116/116
- ����: ���������֤(���û�)

## ��886: ����ʧ�ܾ�Ĭ(���)
- [x] ��ͼ + rdp ����ʧ�ܲ� MessageBoxW; ��������󴰿�; �����; ȫ�� 116/116
- ����: ���������֤(���û�)

## ��887: ���ܿ�ʹ��ʧ�ܾ�Ĭ(���)
- [x] MessageBoxW ���� winscard �����÷�֧; �����; ˫�� 67/421; ȫ�� 116/116
- ����: ���������֤(���û�)

## ��888: ������ʧ�����˿ɼ�(���)
- [x] ���� return 2 ǰ�� MessageBoxW; ���α���ȫ��; ˫�� 68/427; ȫ�� 116/116
- ����: ���������֤(���û�)

## ��889: --save-rdp ʧ�ܾ�Ĭ(���)
- [x] ����ʧ�ܲ� MessageBoxW; ���α���ȫ��; ˫�� 69/434; ȫ�� 116/116
- [x] ����: ����������� rdpdr, ���ܴ� live ֵ(�ѻ��˲�����)
- ����: ���������֤(���û�)

## ��890: ����ʾ�����ű������(���)
- [x] SetTitle ��Ϊ����ȫ������; ����� 2; ˫�� 70/437; ȫ�� 116/116
- [x] ������: ����Ԥ��/������������ ApplyZoomInput ��ȷʵ��(�� 13 ��ȫ���ǲ���)
- ����: ���������֤(���û�)

## ��891: �����б���ֻ���״���(���)
- [x] kConnecting �������ȫ������; ����� 2; ˫�� 71/440; ȫ�� 116/116
- [x] windows[0] ȫ������˶����(��Ⱦ�ౣ��, ����/�˵�����ȫ����)
- ����: ���������֤(���û�)

## ��892: Debug ���� use-after-free(���)
- [x] Harness ��Ա˳������(client �������); ��֤ EXIT=3 -> �޸� EXIT=0; ���츴�ֱ���
- [x] Debug + Release ˫���� 116/116 100%; ���� 0e0w
- ����: ���������֤(���û�)

## ��893: ��ָ������˳��ͬ���Ų�(���)
- [x] 27 �����ó�Ա + 5 ���� + main/Client ����˳��ȫ�˶�; ��Ʒ����ͬ��ȱ��
- ����: ���������֤(���û�) / �µ�ȱ����

## ��894: CLI �ߴ緶Χ����Э��(���)
- [x] ParseDimensionArg �� 200..8192; ���в�������ͬ��; ����� 2; ˫���� 116/116
- ����: ���������֤(���û�)

## ��895: --port 0 ��Ĭ����(���)
- [x] ���� ParseTargetPort(�ܾ� 0), ParsePort ���� ephemeral ����; λ�ò�������; ����� 1; ˫���� 116/116
- ����: ���������֤(���û�)

## ��896: .rdp bpp © 4(���)
- [x] ����ֵ��� 4; ������ 4bpp ����; ����� 3; ˫���� 116/116
- ����: ���������֤(���û�)

## ��897: ���涪ʧ Experience/��������(���)
- [x] ���� CarryConsumedSettings + WriteRdpFile �� 10 ��д����֧; ������������; ����� 1; ˫���� 116/116
- ����: ���������֤(���û�)

## ��898: �ֶ��������� + ����ü�(���)
- [x] builder/Carry/Writer ����������� = 0 ȱ��; д��ת��������߽�˶���ȱ��; ��Ⱦ����Դ������ȷ
- [x] plan/process �鵵�ü�(224KB->3.7KB / 170KB->20KB)
- ����: ���������֤(���û�)

## ��899: ¼��������˿ɼ�(���)
- [x] �Ự�������ܱ���¼��·����ʧ��; �����ս�Ϊ recording_path(); ����� 1; ˫���� 116/116
- ����: ���������֤(���û�)

## ��900: ��˷����������������(���)
- [x] �������ӡ data blocks / capture bytes; ����� 2; ˫���� 116/116
- [x] C9 ɨ�� 403 getter, 233 �������߷������(�������Ϊ����/�����/�ڲ����)
- ����: ���������֤(���û�)

## ��901: �ͻ��� getter ���(��֤α, ��Ķ�)
- [x] 2 ���������� getter ȫ����ʵ: SetRejectedPduSink ���� main.cpp:1949 ����(RTSC_PDU_REJECT_TRACE), audio_input_attached ������ֵ����ɼ�
- [x] �Ƴ�������������������; �ؽ� 0e0w; 73/443 + ȫ�� 116/116
- ����: ���������֤(���û�)

## ��902: ¼���ֽ������ɼ�(���)
- [x] ¼�����ܴ�ӡ PCM �ֽ���; ����� 1; ˫���� 116/116
- ����: ���������֤(���û�)

## ��903: --help δ��¼�ߴ緶Χ(���)
- [x] usage �� 200-8192 ���ܾ�����; ���������� ReadSource �� target; ����� 1; ˫���� 116/116
- ����: ���������֤(���û�)

## ��904: --help ���ſ�ݼ� Ctrl+1..7(#33)(���)
- [x] usage �� 1..7 �� 300/400/500%; ˫��������; ����� 2; ˫�� 76/447; ȫ�� 116/116

## ��905: --drives='*' ʧЧ(#34)(���)
- [x] SelectDrives ���� '*' �� 'ALL'; ���� drive_enum_star_matches_the_documented_spec; ����� 1; ˫�� 116/116
- �Ѻ˶���ȱ��: usage ȫ�� --/б��ѡ����н�����֧(0 ȱʧ), zoom 0.5..5 �� ClampZoom һ��, bpp/port/Ĭ��ֵ��ʵ��һ��, --shell/--shell-wd ��������������

## ��906: --usb-spec/--no-usb δ�ĵ���(#35)(���)
- [x] usage �������ؼ� fail-closed ����; �����޶� usage ����Ƭ(ȫ�����������н�����֧=������); �����������; ˫�� 116/116
- �Ѻ˶���ȱ��: zoom 0.5..5/ClampZoom һ��, bpp/port Ĭ��ֵһ��, --shell/--shell-wd ��������㴫��, 29 �� -- ѡ�� + 12 ��б��ѡ����н�����֧

## ��907: help ������(#37) + '*' ���涪ʧ(#38)(���)
- [x] �ָ� --drives / --usb-spec ����˳��; ���������佻��; ˫�� 78/453
- [x] SpecToDriveRedirect ���� '*'; ���� round_trips_star; ˫�� 12/54; ȫ�� 116/116
- [x] ���������: 223 ��Դ�� find ����, ע�����к�ѡ 1 ��������Ϊ������
- ֤α: multimon ��������/pending_input ����/transport ��/audio ��/dialog_state ȫ����ȱ��

## ��908: �Ϸ�д������ʧ�ܾ�Ĭ(#39)(���)
- [x] WM_DROPFILES ʧ�ܷ�֧�� MessageBoxW ������ԭ��; ������Ƭ WM_DROPFILES..WM_PAINT; ɾ�������� 1; ˫�� 124/706 + 124/704; ȫ�� 116/116
- ����: �������ϴ�������Ĭ�㡢window_win32 ���� MessageBox ȱ��

## ��909: Զ�˼�����Ӧ��ʧ���޳���(#40)(���)
- [x] local_apply_fail_count + apply_fail= ����ֶ� + main ����; ��֤ 2/1; �����; ˫�� 158/861 + 43/210; ȫ�� 116/116
## ��910: ����/������Ϣ�Ի��� DPI ����(#41)(���)
- [x] help_dialog + connection_info_dialog ȫ�������� DPI ����; ������ȷƥ���㳣��(regex); ����� 1; ˫�� 79/461 + 124/706; ȫ�� 116/116
- �Ѻ˶���ȱ��: diag_format 19 ���ṹ��� main ����(�ű�����ȫΪ��Ԫ/Ƕ������), usage �� %% ֻ�� printf ����, help �Ի��򲻼�װ�ǰ����鿴��Ϊ���������µ��������
## ��911: �����Ի�����Ӧ WM_DPICHANGED(#42)(���)
- [x] help/conninfo ������ WM_DPICHANGED ���ؽ��ؼ�; ������Ϊ��ȷ "WM_DPICHANGED:"; ����� 1; ˫�� 80/463; ȫ�� 116/116
## ��912: �۵���ť�� 8(#43) + DPI ���δ���贰��(#44)(���)
- [x] ToggleDetails �� Sx(8); WM_DPICHANGED ���� frame; �������� 1; ˫�� 82/469 + 124/706; ȫ�� 116/116
## ��913: ToggleFullscreen �𴰿�ȡ��(#45)(���)
- [x] ��Ϊ��һ target Ӧ����ȫ������; ����˫����; �ɱ������� 1; ˫�� 125/709 + 125/707; ȫ�� 116/116
## ��914: PresentRect �ü���׼����(#46)(���)
- [x] �ü��� row_bytes ���� dib_width_/dib_height_; ����˫����; ����� 2; ˫�� 126/713 + 126/711; ȫ�� 116/116
## ��916: ���� resize ������У��(#48)(���)
- [x] Resize ���滻 surface_ ǰУ�� kMaxDibBytes; �������Կ�ִ�бȽ�; ����� 1; ˫�� 127/716 + 127/714; ȫ�� 116/116
- ��Լ���ѽ���: 116 �������׼����������̵�(�� process.md)
## ��917: Resize ��ֵ�� Surface ���޲�һ��(#49)(���)
- [x] ����ͳһΪ kMaxSurfacePixels + Surface ����У��; ˫����; ˫�� 128/719 + 128/717; ȫ�� 116/116
## ��918: �໥һ�������(4 ��֤α)(���)
- [x] D2dPresenter::Resize / ConnectionBar DPI �ؽ�˳�� / Tick pinned / usage �����İ� ȫ���˶���ȱ��; ȫ�� 116/116 ��2
## ��919: usage ©�� 4 ����ʵ�ֿ���(#51)(���)
- [x] --bitmap-cache-dir / --rail / --no-redirect-com / --no-redirect-printers ���� usage; ��֤ 4 ���� FAIL �� OK; ���� 1 failing; ȫ�� 116/116 ��2
## ��920: connect �Ի���ԭ�� EDIT ���岻�� DPI(#52)(���)
- [x] field_font_ �� Sx(-14) �ؽ� + WM_SETFONT + �����Ǽ�; ��֤�� FAIL �� OK; ���� 1 failing(���������֤�� 1); ȫ�� 116/116 ��2
## ��921: help/conninfo ԭ���ؼ����岻�� DPI(#53)(���)
- [x] ���Ի��� ui_font_(-Sx(16)) + apply_font + ����; ��֤ 4 ���� FAIL �� OK; ˫�ļ����Ա���� 1 failing; ȫ�� 116/116 ��2; ������ f7b8d97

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