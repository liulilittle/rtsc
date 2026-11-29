# 渲染「闪烁/撕裂/黑屏」诊断与修复设计（2026-11-08）

## 背景与症状
用户报告 UI 渲染存在「闪烁/撕裂/黑屏」。经真机联调（192.168.1.7:3389，`--tls-insecure --seconds 10 win32`）实测：
- 会话成功建立、active、1280x1024、1309568/1310720 非黑（99.9%），**无整体黑屏**。
- 渲染帧序列（fps 行 rendered）：`8, 0, 3, 8, 0, 0, 0, 0, 1.5`。
  - **静默秒 rendered=0**：说明窗口并非每帧重绘，空闲时不渲染（符合 60fps 上限 + 脏区空跳过）。
  - **更新秒渲染数极少（3~8）**：远低于 1 秒 60 帧上限 → 每次渲染间隔 ~125-333ms，即**更新是低频突发**，不是连续动画。
- `dirty 1280x1024` **恒为全尺寸**：每次标记的脏区都是整屏 → 局部刷新未生效或 orders/指针移动触发 coarse（整屏）。
- `pdus: fast=140/45 ops=1338`、`bitmap=0 orders=38 pointer=5`：本次会话主要走 orders（GDI orders 逐条应用），orders 命中 coarse → mark_all_dirty → 整屏 dirty。

## 已排除（证据）
- 整体黑屏：否（99.9% 非黑，quadrants 正常）。
- 同线程并发写后缓冲：否（src/client/src/ui 无 std::thread/mutex；WM_PAINT 与 PresentRect 同消息泵互斥）。
- WM_ERASEBKGND 双重绘制：否（无 hbrBackground）。
- WM_PAINT 绕过脏区：否（批87 已用 ps.rcPaint）。
- progressive_tiles_ 旧维度：否（批654 已修）。
- D2D 默认激活：否（RTSC_RENDER 未设 = GDI）。

## 候选根因（静态审计，置信度）
| # | 缺陷 | 症状 | 证据 | 置信度 |
|---|---|---|---|---|
| A | D2D 模式 WM_PAINT 先 Repaint(画旧 overlay) 后 Compose(更新 overlay) → bar 状态变化闪一帧 | 闪烁 | window_win32.cpp:876-883 vs :902-903 | 中（D2D 未默认激活） |
| B | 单一后缓冲无 front/back 交换，系统级重绘可读到半更新 DIB | 撕裂/闪烁（遮挡暴露时） | window_win32.cpp:432-444 + :898-900 | 低-中 |
| C | 多窗口 view_dirty 全量重绘用 windows[0] 尺寸构造 dirty，多屏漏绘边缘 | 黑屏/残影（多屏） | main.cpp:3564-3569 | 低（单屏不可复现） |
| D | Resize 后 WM_PAINT 用旧 bits_/尺寸 | 闪烁/黑屏（resize 瞬） | window_win32.cpp:292-301 | 低（已论证自洽，倾向排除） |
| E | WM_DPICHANGED 缩小高度时 InvalidateBar 少失效旧条带 | 残留条带 | window_win32.cpp:510-527,1220-1228 | 低 |

## 关键缺口：默认 GDI 路径的「闪烁」根因未定
静态审计**未能在默认 GDI 路径定位确定根因**。真机 fps 数据显示「更新突发 + 每次全脏」——这更像**服务器以低频整屏重绘**（RDP 桌面静止时本来如此），而非客户端缺陷。必须运行时验证才能定性。

## 验证计划（运行时，不改产品代码）
1. **CDP 采样**：启动会话后采 `frames`（cap 8）+ `dirty` + `state`，得到渲染节奏与脏区序列。（当前 "ui thread did not answer" 需先排查：队列 5s 超时 vs 会话状态。）
2. **量化 dirty 序列**：连续采样 10s，统计 dirty 是否恒 1280x1024；若是，确认是服务器整屏推送还是客户端标脏错误。
3. **对照 mstsc**：同一服务器用系统 mstsc 观察是否有同样低频整屏更新（区分服务器行为 vs 客户端缺陷）。
4. **遮挡-暴露实验**：用其他窗口遮挡 RTSC 再移开，抓屏看是否有半帧条纹（验缺陷 B）。

## 修复路线（待你选定）
- **路线 1（推荐）先诊断后最小修**：完成上述验证 → 若确认默认 GDI 无缺陷（仅服务器低频整屏），则把 A/E 作为 D2D/DPI 独立小修；B 仅在量化到真实撕裂时才做 ping-pong。
- **路线 2 直接修 A+E**：不等运行时验证，按静态审计修 D2D overlay 顺序与 DPI 失效矩形（改动小、风险低）。
- **路线 3 架构性**：引入双缓冲 ping-pong 彻底消除撕裂路径（改动大，需先量化收益）。

## 约束
- 单次命令 < 60s（GUI 用 `--seconds` 有界）；禁止阻塞读 stdout。
- 禁止 git checkout/reset/restore；禁止重启物理机。
- 测试纪律：TDD 红证先行 + 变异反证 + C0 双配置 + 单套件<30s。
