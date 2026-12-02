# Batch 942 审计 A 摘要（AI-1 / 渲染正确性）

完整报告：`F:\rtsc\evidence\batch942-audit-a\report.md`
工件目录：`F:\rtsc\evidence\batch942-audit-a\`（产品代码零修改）

## 缺陷清单

| 编号 | 症状 | 证据 | 置信度 | 最小修复 |
|---|---|---|---|---|
| A-1 | 拖窗/遮挡恢复/菜单时撕裂、旧帧回退 | `src/ui/window_win32.cpp:445-452` → `:458-459` → `:979-982`；红证 `gdi-probe-red.txt` P2/P3/P5 | 确认（真实窗口红证+变异判别） | 脏行直写 front，删除 swap 发布语义 |
| A-2 | 缩放/非 1:1 时四周残留旧桌面像素 | `src/client/graphics.cpp:2296-2312` + `:2367`；红证 `letterbox-red.txt` L2/L3 | 确认 | 整源帧清 4 条 bar，并把 bars 并进 `present_out` |
| A-3 | D2D 呈现器失败后窗口整块变黑 | `src/ui/window_win32.cpp:423-433` → `:979`；红证 `d2d-fallback-red.txt` P14 | 确认 | 回退时强制整屏 GDI 重转 |
| A-4 | WM_PAINT 内 Repaint 失败 ⇒ 无效区被验证但未画 | `window_win32.cpp:954-962` | 中（路径确定，像素后果同 A-3） | 失败后当帧落到 GDI 分支 |
| A-5 | D2D 下连接栏变化晚一帧/空闲时不动 | `window_win32.cpp:959` → `:985`；`window_win32_d2d.cpp:299-333`（Compose 无 EndDraw） | 中（顺序确证；像素未验证 W5） | Compose 后补 DrawFrame |
| A-6 | 现有 D2D 颜色测试是假绿（颜色错 ⇒ SKIP） | `tests/test_d2d_render_path.cpp:312-316`、`:326-331` | 确认 | 颜色不符必须 FAIL，仅 CLR_INVALID 可跳过 |
| A-7 | 指针移动 1px ⇒ 整屏 100% 重绘 | `graphics.cpp:366-379` → `:547-554`；实测 `cursor-dirty.txt` | 确认（性能数字归 AI-2） | 指针移动只标旧/新矩形 |
| L-1 | 依赖 `SelectObject(dc,NULL)` 去选的未定义行为 | `window_win32.cpp:1390-1391`；`gdi-semantics.txt` P9 `deselected=0` | 高（行为实测）/ 崩溃未验证 | 显式选回 stock 或先拷贝后删 |

已证伪：DIB/连接栏位图泄漏（40 次 Resize、200 次 Recreate、24 次 D2D Resize，delta 全 0）；
首帧 Present 不可见；`SelectObject(NULL)` 后立即 Use-After-Free。

## 关键红证（真实窗口像素回读）

```
P2 coalesced3: f0=255,0,0 f1=40,40,40 f2=0,0,255  p2_all_frames_visible=0
P3 stale_repaint: after_f0=40,40,40               p3_old_frame_survives=0
P5 full_repaint: mismatched=9/696                 p5_complete_frame=0
```

修复变体 fix2 全绿，变异体 mut2 必红（P2/P3/P5/P6 全 FAIL）。

## D 项复核

`rtsc_ui_tests` 的 `gui_usb_count_uses_confirmed_add_device_event` 是 **batch941 C2 未完成残留**，
非本轮引入：测试不在 HEAD（`git show HEAD:tests/test_ui.cpp` 无此名），
`tools/rtsc_gui/main.cpp:3603` 仍是 `else if (rdpusb->AddDevice(...))`，
`:2762-2763` 构造缺少 `&usb_provider`，全文无 `OnDeviceAdded`。
处置：保留为红门，由 C2 在 main.cpp 空闲时完成，禁止删除/跳过。

## 回归

`rtsc_ui_tests` 1 failing（C2 残留）；`present_path`/`d2d_render_path`/`view`/`graphics`/`surface`
全绿。即：现测全绿仍有 A-1/A-2/A-3 三个用户可见缺陷 ⇒ 覆盖缺口在"真实窗口多帧像素一致性"
与"跨帧持久 surface 的 bar"。

## 待办 / 交接

- A-1 修复会额外让 `tests/test_ui.cpp:2588/2599/2607` 三条结构守卫变红，执行 AI 必须同批改写。
- 修复后受影响套件：`rtsc_ui_tests`、`rtsc_present_path_tests`、`rtsc_d2d_render_path_tests`、
  `rtsc_view_tests`、`rtsc_graphics_tests`（无需跑协议/通道套件）。
- 未取得真实 RDP 会话的现场逐帧证据；"拖动远端窗口 ↔ A-1+A-7 组合"是强推断，
  执行阶段需用 `fps:` 行的 `dirty WxH` / `present ms` 交叉验证。
