# batch942 审计 B 报告（变形 / 性能 / UI 缺陷）

角色：独立审计 AI-2。范围：变形、性能、丑/功能不完善。产品代码零修改（`git status -- src/client src/ui include` 为空）。
所有红证工件在 `F:\rtsc\evidence\batch942-audit-b\`，可独立重跑。

---

## 0. 反思（先于结论）

| 检查项 | 结论 | 偏差 | 纠正措施 | 证据位置 |
|---|---|---|---|---|
| 探针是否真的测量了声称的行为 | `probe_dirty` 时序段标错 | 该段没调 `set_zoom`/`set_fit`，"0.8x" 实际是 1:1 裁剪拷贝（0.096 ms），会误导 | 弃用该段数字，改用显式设置视图的 `probe_view2` / `probe_fitcost` | probe_dirty.out.txt 时序段 vs probe_view2.cpp:95-120 |
| 光标热点断言是否被 coarse 全屏掩盖 | 首次 `probe_cursor` 全 PASS 是假绿 | `coarse_dirty` 把脏区扩到整屏，热点缺陷不可见 → 测试不具判别力 | 复制产品 graphics.cpp 到证据目录做"去 coarse"变异副本，缺陷立刻显形（4 幽灵像素） | probe_cursor.out.txt（PASS）vs probe_cursor_mut.out.txt（FAIL） |
| multimon 断言方向是否写反 | 首版断言写反，产品版反而 PASS | 断言期望值颠倒 | 改为"脏区必须落在 surface 空间（dirty.left≈1100）"，产品版 FAIL、去 coarse 变异仍 FAIL | probe_multimon_cursor.out.txt / probe_multimon_mut.out.txt |
| 真实窗口探针能否编译链接 | 需 `#undef CreateWindow` + 补 cliprdr/proto 库 | 首版链接失败两次 | 修 include 顺序与链接库，现已稳定出报告 | probe_realwin.cpp:13-22 |
| 是否污染产品代码 | 无 | 所有变异体都是证据目录里的**副本**，用 `/FORCE:MULTIPLE` 覆盖链接 | 收尾用 `git status -- src include tools tests` 复核（仅 batch941 C2 的既存改动） | 本报告 §7 |
| AI-1 结论是否只信不验 | A-1/A-2 独立红证复现；A-3 只做了源码级复核，明确标"未运行验证" | 差点把 A-3 也写成"已确认" | 按 W5 标注 | §6 |

教训：**在 `coarse_dirty`/整屏兜底存在时，任何"局部脏区"断言都可能假绿**。本批所有局部断言必须同时用"去 coarse 变异体"跑一遍才算有效。

---

## 1. 变形结论：**是（已红证），且是默认行为**

### 1.1 机制

`src/client/view.cpp:70-72`（fit 分支）：

```
scale_x = dst_w / src_w
scale_y = dst_h / src_h          // 两轴独立，不取同一因子
```
`view.cpp:82-97` 再令 `vt.width=dst_w; vt.height=dst_h; x=y=0`，即**整屏非等比拉伸**，无黑边。

`view.cpp:96` 的 `vt.scale = min(scale_x, scale_y)` 只用于状态栏文本，**不参与绘制几何**（注释自己也承认）。

### 1.2 默认启用

`tools/rtsc_gui/main.cpp:1631-1633`：

```
bool fit_arg = args.size() >= 10 ? fit_value != 0
                                 : !(have_rdp_file && rdp_file.smart_sizing == 0);
```
- 无 `--rdp-file`、无第 10 个位置参数 → `fit_arg = true`。
- 仅在 `.rdp` 明确 `smart sizing:i:0` 时才是 1:1。
- `--seconds/--frames/backend` 不影响该判定；`--rdp-file` 反而可能把它关掉。

即：**默认启动 = fit = 非等比拉伸**。

### 1.3 量化（红证）

`probe_view2.out.txt` T4 / `probe_dirty.out.txt` R4：

| 场景 | sx | sy | 拉伸比 sx/sy |
|---|---|---|---|
| 1280x1024 → 1920x1080 | 1.5000 | 1.0547 | **1.422（圆变扁）** |
| 1280x1024 → 1904x1021（真实机器） | 1.4875 | 0.9971 | **1.492** |
| 1920x1080 → 2560x1080 | 1.3333 | 1.0000 | **1.333** |
| 1920x1080 → 2560x1440 | 1.3333 | 1.3333 | 1.000（正常） |
| 同尺寸 | 1.0000 | 1.0000 | 1.000（正常） |

断言 `ASSERT aspect_ratio_kept: FAIL`（probe_dirty R4）。

### 1.4 设计意图 vs 用户感知

- 这是**有意为之**：`git show f7b8d97 -- src/client/view.cpp` 把旧的 `scale=min(sx,sy)` 信箱规则改成两轴独立，理由是 mstsc `StretchBlt` 目标矩形 = 客户区（`docs/spec/scaling-evidence.md` E1）。
- 但 mstsc 的 smart sizing **默认关闭**；本前端把它设成默认开启，于是"mstsc 的可选拉伸"变成"RTSC 的默认变形"。
- 叠加最近邻放大（`resample.cpp:62-67`、`view.cpp:176-179`）在 1.4875x 下文字/图标出现锯齿块。用户口中的"又丑又难看/各种变形/画面扭曲"就是这两条叠加，证据充分。

### 1.5 最小改法（二选一，需 owner 决策）

- **方案 A（推荐）**：fit 改为等比 + 黑边（`scale=min(sx,sy)`，`vt.width=round(src_w*scale)`，居中）。`mut_view_fit.cpp` 已验证可实现：R4 转 PASS、R2 转 PASS（`probe_dirty_fixed.out.txt`）。但会打破 `tests/test_view.cpp` 里 9 个「fit 必须两轴独立」用例 + 1 个基准用例（`view_tests_aspectfix.out.txt`：10 failing / 168 checks 红）。这些测试是"契约文件"，改代码必须同步改契约，不能偷偷改。
- **方案 B**：保留非等比，但**默认不 fit**（`fit_arg` 默认 false，只有显式 `fit=1` 或 `.rdp smart sizing:i:1` 才开）。改动一行、零测试破坏，但用户最大化后仍需手动切 fit。

不建议"两者都留但默认 fit"——那正是现在的状态。

---

## 2. 性能热点（行号 + 量级）

测量环境：`build/ui-main` Release，本机；fit/zoom 均显式设置。

### H1【致命】默认 fit 在常见分辨率下超过一帧预算

`test_view.cpp:1623` 的基准只覆盖 `1280x1024→1904x1021`（单轴放大、单轴微缩，走 batch770 单 tap 快路径）。**现代桌面分辨率落在通用双轴 tap 路径**：

`probe_fitcost.out.txt`（=`RenderTo` 全屏一帧，1904x1021 客户区由 `probe_metrics.out.txt` 实测确认 = 1080p 最大化后的真实客户区）：

| 源桌面 → 客户区 | 每帧 | 占 16.7 ms |
|---|---|---|
| 1920x1080 → 1904x1021（最大化 1080p） | **20.4–21.6 ms** | **122–129%** |
| 2560x1440 → 2544x1381（最大化 1440p） | **35.0–37.9 ms** | **210–227%** |
| 1920x1200 → 1904x1021 | 20.4–24.2 ms | 122–145% |
| 1680x1050 → 1600x900 | 20.4–21.8 ms | 122–131% |
| 1280x1024 → 1904x1021（已优化形状） | 6.0–6.6 ms | 36–40% |
| 1920x1080 → 1920x1000（仅 y 缩 0.926） | 11.3–11.5 ms | 68–69% |

结合 `main.cpp:3062` 的 16 ms 帧门与 `3060-3062` 注释的 60 FPS 目标：**1080p 及以上桌面在最大化窗口里，单帧渲染本身就吃掉整个帧预算**。这就是"UI 性能问题"的定量根因。位置：`src/client/resample.cpp:497-572`（通用双轴 tap 乘积）在此几何下被选中，`view.cpp:117-129` 的 `ChooseResample` 只要任一轴缩小就进 kArea，没有"双轴都缩时仍用整数箱快路径"的判断（只有 `sn%dn==0` 才 uniform）。

### H2【致命】指针 1 像素移动 → 整屏 100% 脏

`src/client/graphics.cpp:366-380`：`kPtrPosition` 分支先 `MarkSurfaceRectDirty` 两次（旧/新位置），**随后在分支内 `coarse_dirty = true`**（`:378`），尾部 `:547-554` 立刻 `mark_all_dirty()`。

红证 `probe_perf.out.txt` P1：1920x1080 上 1 像素移动 → `dirty=(0,0,1920,1080)`，100%。`probe_perf` P2：局部内容 120x120 帧 0.065 ms，加一次指针移动后 5.93 ms（**91x**）。在 fit 几何下每帧 6.4 ms（`probe_view2.out.txt` T2）。

后果：拖动远端窗口时，服务器每个 pointer-position PDU 都触发整屏重采样；用户看到的是低帧率 + 撕裂（与 AI-1 的 front-buffer 缺陷叠加）。

**重要交叉发现**：单独删掉 `:378` 的 `coarse_dirty` 会**暴露第二个缺陷**——`MarkSurfaceRectDirty` 用的是 `pointer_x_`/`pointer_y_`（桌面坐标、且**未减热点**），而 `DrawCursor`（`:2754-2762`）画在 `(cx-hot_x, cy-hot_y)` 且减了 `origin_x_`。`probe_cursor_mut.out.txt`（去 coarse 变异体）：dirty=(20,20,25,24)，光标实际画在 (19..22,18..21) → **4 个幽灵像素残留 + 4 个像素画在 present 矩形之外**。所以修复必须是"两个一起改"：脏区改成 `(x-hot_x-origin_x, y-hot_y-origin_y, w, h)` 且不升级为全屏。

### H3【高】单一并集脏区造成放大

`include/rtsc/client/graphics.h:58-67` `Rect::Union` + `graphics.cpp:659`：脏区始终是**一个**包围盒（mstsc 是按矩形逐个重绘）。

红证 `probe_dirty.out.txt` R5：两个 64x64 更新分别落在 (0,0) 和 (1800,1000) → dirty=(0,0,1864,1064)，**放大 242 倍**（8192 像素 → 1,983,296 像素）。任何"左上角图标 + 右下角时钟"同时变化的帧都会整屏重采样。

### H4【中】每帧整屏上传/转换（仅在已整屏脏时才有意义，但会叠加）

- `src/ui/window_win32.cpp:445-452`：`RgbaToBgra` 对脏行转换；整屏时 1904x1021 实测 **0.197–0.218 ms**（`probe_perf.out.txt` P3），7.42 MB/次。
- `window_win32.cpp:980-982` 的 `BitBlt` 只拷 `ps.rcPaint`，这点没问题。
- 60 fps 下整屏脏意味着 **445 MB/s** 像素流量（`probe_perf.out.txt` P4）；本身不致命，但和 H1 的 20 ms 重采样叠加后必然掉帧。

### H5【中】DIB 每帧并不重建（澄清，非缺陷）

`RecreateBitmap`（`window_win32.cpp:1361-1444`）只在 `Resize` / 初始化调用；`PresentRect` 只做转换+swap。AI-1 报的 resize 2.45 ms/次属同一处，不重复。

### H6【已澄清的误报】

`probe_dirty.out.txt` 时序段的 "0.8x = 0.096 ms" 是探针缺陷（未设 zoom，实际 1:1 裁剪）。真实 0.8x 见 `probe_view2.out.txt`：**14.97 ms**（1920x1080→1536x864）。1:1 全屏 0.085–0.18 ms；32x32 局部 0.0002 ms（**整屏 : 局部 ≈ 900x**），说明局部重绘机制本身是好用的，问题是它总被升级为整屏。

---

## 3. 丑 / 功能不完善（只列可核查项）

| # | 现象 | 证据 | 性质 |
|---|---|---|---|
| U1 | 默认 fit 非等比 → 圆形变椭圆 | §1；`view.cpp:70-72`；`main.cpp:1631-1633` | 用户症状主因 |
| U2 | **缩放模式无平移（pan）**：zoom>1 时只显示左上角，无法滚动到其余部分 | `view.cpp:110-113` `vt.x=(dst_w-w)/2` 且 `<0` 时钳 0；全仓 grep 无 `WM_VSCROLL`/`ScrollWindow`/pan 逻辑（仅有远程滚轮转发 `main.cpp:4184-4189`）。`probe_view2.out.txt` T5：zoom 2.0 时 dest=2560x2048 at (0,0)，可见仅 1280x1024/2560x2048 | 功能不完善（mstsc 有滚动条） |
| U3 | 最近邻放大让文字/图标呈块状 | `resample.cpp:62-67`；`view.cpp:176-179`；`docs/spec/scaling-evidence.md` E7 | 有意对齐 mstsc，但与 U1 叠加即"丑" |
| U4 | `usage()` 文案与实际默认不符：`main.cpp:239` 写 "zoom: 1.0 = 1:1 (the default)"，实际默认 fit=true；`main.cpp:234-235` 又说"默认 1:1 lossless" | `main.cpp:239`、`main.cpp:1631-1633` | 文档/行为不一致，可直接修正 |
| U5 | 连接栏每个 WM_PAINT 新建/销毁 2 个 HBRUSH（可见时） | `window_win32.cpp:1326-1329`、`:1338-1340` | 轻微；可缓存为成员（`menu_background_` 已是这个模式） |
| U6 | 连接栏按钮字形用系统默认字体，未随 DPI 缩放；而栏高/按钮尺寸是 DPI 缩放的 | `window_win32.cpp:1319-1351` 无 `CreateFont`/`WM_SETFONT`；对比对话框 `connect_dialog_win32.cpp:481-483` 有 `Sx()` 与字体 | 高 DPI 下字形与按钮不匹配（"丑"） |
| U7 | View 菜单缩放项在 fit 模式下无勾选 | `window_win32.cpp:1129` `tick_zoom = !view_state_.fit` | 行为正确，但"无任何勾选"的用户感知是 bug，建议勾 fit 项 |

（连接栏绘制成本：只在全屏且可见时发生，且是 WM_PAINT 级而非帧级；量级远小于 H1 的 20 ms，故不列为性能热点。）

---

## 4. 红证断言（全部可重跑，均在 evidence/batch942-audit-b/）

| 断言 | 探针 | 产品版结果 | 备注 |
|---|---|---|---|
| `aspect_ratio_kept` | probe_dirty R4 / probe_view2 T4 | **FAIL**（1.422x 拉伸） | 变形主证 |
| `pointer_move_dirty_is_small` | probe_dirty R1 | **FAIL**（100% 脏） | H2 |
| `one_pixel_move_dirty_under_2000px` | probe_perf P1 | **FAIL**（2,073,600 px） | H2 |
| `two_small_rects_dirty_is_small` | probe_dirty R5 | **FAIL**（242x 放大） | H3 |
| `move_frame_under_5ms` | probe_view2 T2 | **FAIL**（6.445 ms/帧） | H1+H2 |
| `zoom_out_bars_clean` | probe_dirty R2 / probe_view2 T3 | **FAIL**（bar 仍是旧像素，present 只含图像） | 与 AI-1 A-2 同源，独立复现 |
| `draw_stays_inside_present` | probe_dirty R3 | **FAIL**（58 个像素画在 present 外） | 光标画到 bar 上而 present 不含 bar |
| `multimon_cursor_dirty_is_in_surface_space` | probe_multimon_cursor | **FAIL**（dirty.left=300，光标画在 1101） | 新缺陷，见 §6 |
| `front_buffer_holds_a_complete_frame` | probe_realwin | **FAIL**（全窗 invalidate 后旧帧带变黑） | 独立复现 AI-1 A-1 |
| `hotspot_offset_no_ghost` / `cursor_inside_dirty` | probe_cursor | PASS（被 coarse 掩盖） | 需配合变异体 |
| 同上 | probe_cursor_mut（去 coarse 变异体） | **FAIL**（4 幽灵 + 4 越界） | 证明热点缺陷真实 |

真实窗口探针必须在交互桌面上跑（`probe_realwin` 已在本机出结果；无桌面/锁屏时会 SKIP）。

---

## 5. 变异方案（已验证的判别力）

| 变异体 | 改法 | 预期 | 实测 |
|---|---|---|---|
| `mut_view_fit.cpp` | fit 改等比 + 黑边（`scale=min(sx,sy)`，宽高按比例，居中） | R4/R2 转绿；现有 fit 契约测试转红 | `probe_dirty_fixed.out.txt`：R4 PASS、R2 PASS；`view_tests_aspectfix.out.txt`：10 tests / 168 checks 红 → 测试确实在锁当前契约 |
| `mut_graphics.cpp` | 删 `:378` 的 `coarse_dirty = true`；`clear_if_hit` 用 dst 钳制而非 (cx0..cx1)；`present_out` 报整屏 | R1/R2/R3 转绿；光标热点缺陷显形 | `probe_dirty_fixed.out.txt`：R1 PASS(247px)、R2 PASS、R3 PASS；`probe_cursor_mut.out.txt`：热点 FAIL |
| `mut_window_fix.cpp` | 脏行直接写 `front_bits_`，swap 成对双换（净零） | 真实窗口红证转绿 | `probe_realwin_fix.out.txt`：PASS |
| `mut_window_mut.cpp` | 写 `front_bits_` 但保留单次 swap（"修了又换"） | 必须红，否则测试是假的 | `probe_realwin_mut.out.txt`：FAIL（三帧全黑） |

结论：上述测试/探针均有判别力，不是假测试。

---

## 6. 对 AI-1 报告的复核与盲区

### 6.1 我能独立复现的
- **A-1（GDI front 不是完整帧）**：`probe_realwin.out.txt` 红证一致（全窗 invalidate 后 frame0 的红色带变黑）；修复变体 PASS；"写 front 后再 swap" 变异体红。**同意**。
  补充一个 AI-1 没提的**触发面**：`window_win32.cpp:985` 与 `:987` 在每次 WM_PAINT 都会调 `PaintConnectionBar`/`PaintConnectionBarToDib`，连接栏显隐（`InvalidateBar` `:1314`）本身就是一次非 PresentRect 的 WM_PAINT；全屏下鼠标碰顶边/自动隐藏就会触发旧帧回退。这与 AI-1 "只有停止移动指针才显形"的判断一致，但触发频率更高。
- **A-2（letterbox 不清 + present 只报图像矩形）**：`probe_dirty` R2/R3 与 `probe_view2` T3 独立复现，机制相同（`graphics.cpp:2296-2312` 的 clear_if_hit 以 `cx0..cx1` 为界；`:2367` present 只到 `cx1..cy1`）。**同意**，且我的 R3 额外证明 `DrawCursor` 画在 bar 上的像素也在 present 外。
- **A-6（D2D 测试只 SKIP 不 FAIL）**：读码复核 `tests/test_d2d_render_path.cpp:312-316`/`:326-331`，颜色不符只 `printf` + `return`/`NOTE`，确实无法红。**同意**（我未做该测试的变异运行，标注为只读复核）。

### 6.2 我只做了源码复核、未运行验证（W5）
- **A-3（D2D→GDI 回退看到未初始化 DIB）**：`window_win32.cpp:423-431` 成功即 return；`:445-452` 从未写过 DIB；`:962-982` 失败后 blit 旧/空 DIB。逻辑成立，但**我没有运行验证**（需要 D2D 设备丢失注入，属 AI-1 已做）。请以 AI-1 的红证为准。

### 6.3 我发现的、AI-1 未覆盖的新缺陷
1. **[新] multimon 指针脏区错误空间**（§4）：`graphics.cpp:373-377` 用 `pointer_x_/pointer_y_`（桌面坐标）标脏，`DrawCursor`（`:2744-2745`）先减 `origin_x_/origin_y_`。左/上显示器为负原点时（例如 -800），脏区与光标实际像素错开 800 px。`probe_multimon_cursor.out.txt`：dirty.left=300，光标在 1101。当前被 `coarse_dirty` 掩盖（全屏脏），一旦按 H2 修掉 coarse 就会变成可见残影。
2. **[新] 指针热点未参与脏区**（§2 H2 交叉发现）：`probe_cursor_mut` 4 幽灵像素。
3. **[新] 单包围盒脏区 242x 放大**（H3），独立于 A-7。
4. **[新] fit 在 1080p/1440p 分辨率下超帧**（H1），这解释了为什么 A-1 在"拖动远端窗口"时最明显：每帧 20-38 ms 的重采样让 PresentRect 调用频率很低，任何一次外部 invalidate 都更容易落在"两次 Present 之间"。
5. **A-5（D2D Compose 晚一帧）**：我复核了 `window_win32_d2d.cpp:299-333`，`Compose` 只创建/`CopyFromMemory` overlay，不发 `EndDraw`；`DrawFrame`（`:241-265`）才 `BeginDraw/EndDraw`。`window_win32.cpp:954-989` 的顺序是 `Repaint(surface)`→`PaintConnectionBarToDib()`→`EndPaint`，而 `Repaint` 内部 `DrawFrame` 已经画完。所以**连接栏的变化确实要等下一次 `DrawFrame` 才上屏**；AI-1 的 A-5 判断成立。我没有像素级红证（swap chain 不可回读），标 W5。

### 6.4 对 AI-1 "每帧全屏会掩盖 A-1" 的判断
**同意，且有量化**：H2 使指针移动必然整屏 → 整屏帧里 `front` 恰好完整 → A-1 只在"指针静止 + 外部 invalidate（拖动窗口边框/菜单/遮挡恢复/连接栏显隐）"时暴露。这与用户"拖动里面的窗口时闪烁/撕裂"的描述吻合：拖动时服务器同时发窗口位图 + 指针位置，两者交替，整屏/局部帧交替，`front` 内容在"完整"与"仅脏行"之间跳变 → 视觉上就是画面扭曲/撕裂。

---

## 7. 工作树状态（未污染）

`git status -- src/client src/ui include tools tests`：仅 batch941 C2 的既存改动（`main.cpp` 的 reconnect rebind、`tests/test_ui.cpp` 新增的 USB 红门等），**本审计未新增任何产品改动**。证据目录 `evidence/batch942-audit-b/` 为新增未跟踪目录。

### D 项（USB 测试红灯）复核 —— 同意 AI-1
- `git show HEAD:tests/test_ui.cpp` 无 `gui_usb_count_uses_confirmed_add_device_event`（HEAD 无此测试）。
- 工作树 `tests/test_ui.cpp:3360` 有该测试，断言 `OnDeviceAdded`、`(&usb_provider` 构造、去掉 `else if (AddDevice)`。
- 产品 `tools/rtsc_gui/main.cpp:3603` 仍是 `} else if (rdpusb->AddDevice(action.info)) {`；全文 0 处 `usb_provider` / `OnDeviceAdded`。
- 结论：batch941 C2 未完成残留，**保留为红门**，勿删测试。

---

## 8. 建议的修复顺序（供主代理排程）

1. **A-1（front-buffer）** — 像素级正确性，且是撕裂主因；修复面小（写 front、去掉 swap）。
2. **H2 + 热点 + multimon（三合一）** — 同一处 `kPtrPosition` + `DrawCursor` 契约；必须一起改，否则引入幽灵光标。
3. **H1（fit 性能）** — 给"两轴都缩小"加整数/半整数箱快路径，或降级为等比 fit 后比例更简单。
4. **A-2 / present 契约** — 与 A-1 一起改 `RenderTo` 的 present 语义。
5. **U2（pan）/ U4（文案）/ U6（栏字体）** — 功能与观感。
6. **变形方案 A/B** — 需 owner 决策，且必须同步改 `tests/test_view.cpp` 的 10 个契约测试。

未验证项（W5）：A-3 运行时、A-5 像素级、D2D 全链路（swap chain 不可回读）。
