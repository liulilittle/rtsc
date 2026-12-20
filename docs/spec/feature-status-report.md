# RTSC 功能状态报告（2026-12-16）

来源：`docs/spec/feature-inventory.md`（190 项权威清单，逐项带 file:line）。本报告只陈述当前真实状态，不把 UNVERIFIED 标成 PASS。

## 一、本轮已修复的真缺陷（均有双审计+双验证盖章）

| 缺陷 | 根因 | 修复 | 验证 |
|---|---|---|---|
| 关麦克风/摄像头后连接失败 | mstsc_args.cpp 生成 --no-microphone/--no-camera，main.cpp 拒绝（EXIT=2） | main.cpp 补 opt-out 解析 + seeding + 重入 last-wins | gui_cli 5/5、ctest 122/122、双验证 PASS |
| 默认 32bpp 连接必断（0x112F） | capabilities.cpp:798 NSCodec fAllowDynamicFidelity=1 + SetSurfaceBits 触发服务端图形编码失败 | 首字节改 0（合法规范声明，保留其他能力） | 真机默认32bpp：0×0x112F、non-black=1307435、orders>0；双验证 PASS |
| --clipboard/--audio 裸形式被拒（EXIT=2） | usage 承诺裸形式=true（与 mic/camera 一致），但解析仅接受带 `=` 与 `--no-*` | main.cpp:944-983 追加裸 strcmp 匹配、v=true、else-if 处理 --no-*，索引/字段不变 | 进程级裸形式 EXIT=0、.rdp 字段正确；红→绿→4变异全杀；ctest 123/123；双验证 PASS |
| 裸 --usb-spec 越界读（中危 fail-open） | main.cpp:933 `a+11` 越过 NUL（裸形式10字符）读相邻 argv，USB gate 可因参数位置意外开/关；usage 未承诺裸形式 | main.cpp:930 删裸 strcmp 匹配 → 落 catch-all EXIT=2 | 红(裸EXIT=0)→绿(EXIT=2)→3变异全杀；ctest 124/124；双验证 V1/V2 PASS |
| 会话窗口启动可能停留后台（鼠标首点落空） | 连接对话框 owner=NULL 使销毁时前台交还被跳过；会话窗口仅 ShowWindow 无主动聚焦 | window_win32.cpp:409 ShowWindow 后加 best-effort SetForegroundWindow | 红证测试(源码契约)红→绿→变异删聚焦红→恢复绿；C0 0/0；ctest 124/124；真机交互待用户实测 |

反证链：mstsc 32bpp 连同一台机器正常 → 客户端可修缺陷，非服务端故障/环境。

## 二、本轮取得端到端证据的核心功能

| 功能 | 证据 |
|---|---|
| 远程输入转发（鼠标/键盘） | test-pattern --allow-input 注入4事件 → server input_injected 0→871、GUI input_forwarded 0→1499 |
| 默认32bpp持续渲染 | 真机 0×112F / non-black=1307435 / orders>0 / 3轮稳定 |
| 缩放拖动 pan | debug 注入 local 拖动 → pan (0,0)→(-200,-100)，精确对应位移 |
| Ctrl+wheel 缩放 | debug 注入 Ctrl+wheel → zoom 1.0→1.025（fine step） |
| 剪贴板协议双向 | rtsc_server_cliprdr_e2e_tests 3/29 全绿（server↔client round-trip） |
| 连接对话框完整交互 | HTTP debug 接口批量：dialog_set_field×5 + tab:password + password + tls → dialog_click connect → GUI 连真机 session_active=True / host=192.168.1.7 / frames=19（无需桌面注入；推翻原 UNVERIFIED） |
| 会话内缩放快捷键 Ctrl+1/2/4/7/0 | test-pattern server + GUI(debug3506) 注入 local Ctrl+digit → zoom 1→1.0(Ctrl+1)/1.25(Ctrl+2)/2.0(Ctrl+4)/5.0(Ctrl+7)，Ctrl+0→fit=true，与 view.cpp:452-464 预设一致 |

## 三、剩余 UNVERIFIED（按缺口分类，禁止标 PASS）

### A 类：需你在远端 192.168.1.7 配合操作
| 项 | 需要你做的 | 我取证方式 |
|---|---|---|
| 远端剪贴板文本/文件、拖入文件 | 在本地复制一段文字/一个文件，连上后在远端粘贴；或反向 | 真机会话读双端剪贴板内容 |
| 音频输出 | 连接后确认远端有声音（会话播放音频） | rdpsnd 通道计数 + 你的听感确认 |
| 麦克风采集 | 对着麦克风说话 | RDPEAI WAV 录制落盘核对 |
| Display Control 动态改大小 | 连接后拖动 RTSC 窗口改变大小 | DISP 通道 PDU + 桌面分辨率回读 |
| RAIL/RemoteApp | 远端配置一个 RemoteApp 并发布 | rail_client Exec PDU + 应用窗口出现 |
| 错误/失败提示框目视 | 触发一次连接失败 | 窗口级截图 |
| 会话内快捷键远端行为（Ctrl+Alt+End/Pause/Win键等） | 在会话中按这些键 | 专用 PDU 计数 + 远端效果 |

### B 类：需你提供硬件/环境
| 项 | 需要的硬件/环境 |
|---|---|
| 设备重定向（驱动读写/打印/串口/智能卡读卡器/USB/UVC 摄像头） | 对应真实设备接入本机 |
| 多显示器 /multimon | 第二台显示器 |
| 网关/relay/TLS 自签真实环境 | 可达的 RD Gateway 或 rtsc_relay_server 部署 |

## 四、说明
- 已证伪、非缺陷的部分不虚报（如 input_forwarded=0 是读太早的时序假象，不是输入没到远端）。
- 协议/单测覆盖但无真机证据的项标"协议层绿/真机 UNVERIFIED"，不冒充端到端。
- 全量回归：ctest 124/124、C0 0 error/0 warning（2026-12-19 最新）。
- 启动聚焦修复（window_win32.cpp:415）为 best-effort；真机"鼠标首点"是否生效待用户实测，见 docs/spec/live-mouse-diagnosis.md。
- 会话窗口聚焦/同机注入过滤/副屏事件风暴三项旁支审计均定案为非跨机缺陷（batch1067/1068/1069），未强加无关改动。
