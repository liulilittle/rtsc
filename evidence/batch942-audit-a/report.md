# Batch 942 审计报告 A（渲染正确性 / 撕裂）

角色：独立审计 AI-1。本报告只做**审计与验证工件**，未修改任何产品代码
（`src/`、`include/`、`tools/`、`tests/` 零写入）。全部新增文件位于
`F:\rtsc\evidence\batch942-audit-a\`。

审计纪律：
- 每条结论先有**可执行红证**（真实窗口像素回读 / 公共 API 断言），再谈修复；
- 修复方向用**变体文件**（`evidence\batch942-audit-a\variants\`）验证，
  并用**变异体**证明断言有判别力（改坏 → 必红）；
- 拿不到像素/运行时证据的，明确标 **未验证（W5）**，不写成结论。

---

## 0. 结论摘要（缺陷清单）

| 编号 | 症状（用户可见） | 证据（路径:行 / 探针输出） | 置信度 | 最小修复方向 |
|---|---|---|---|---|
| **A-1** | 拖动/遮挡/恢复窗口时画面撕裂、旧画面回退、闪烁（"无垂直同步"感） | `window_win32.cpp:445-452`（只转脏行进 back）→`:458-459`（无条件 swap）→`:979-982`（WM_PAINT 从 front blit）。红证 `gdi-probe-red.txt` P2/P3/P5 | **确认（真实窗口红证 + 变异判别）** | 把脏行直接转进 front（或转进 back 后把脏行同步到 front），去掉"用 swap 发布局部帧"的假设 |
| **A-2** | 缩放/非 1:1 时，远端桌面四周出现上一帧残留的旧画面（边框不刷新） | `graphics.cpp:2296-2312`（清除被钳在图像矩形内，bar 与之不相交）+`:2367`（present 只报图像矩形）。红证 `letterbox-red.txt` L2/L3 | **确认（公共 API 红证 + 变异判别）** | 视图几何变化/整帧重绘时清除 4 条 bar，并把 bar 并进 `present_out` |
| **A-3** | D2D 呈现器中途失败后，窗口整块变黑/显示从未画过的内容 | `window_win32.cpp:423-433`（presenter 成功即 return，GDI DIB 从不维护）→`:979`（失败后 blit 空 DIB）。红证 `d2d-fallback-red.txt` P14 | **确认（真实窗口红证 + 变异判别）**；D2D 为 `RTSC_RENDER=d2d` 可选路径 | 回退时强制整屏 GDI 重转（或让 presenter 与 DIB 双写） |
| **A-4** | WM_PAINT 内 Repaint 失败时，该次无效区被"验证"但未绘制 | `window_win32.cpp:954-961`（失败只 `presenter_.reset()`）→`:962` 的 `else if` 已跳过 →`:984-988` 只画连接栏 | 中（代码路径确定；视觉后果与 A-3 同源，未单独取像素） | `Repaint` 失败后当帧改走 GDI 分支重绘 |
| **A-5** | D2D 下连接栏状态变化（pin 图标/显隐）晚一帧才显示，完全空闲时可能一直不显示 | `window_win32.cpp:959`（Repaint 先 DrawFrame）→`:985`（之后才 `PaintConnectionBarToDib`→`Compose`），`window_win32_d2d.cpp:299-333`（Compose 只更新 overlay，不 EndDraw） | 中（顺序可证；像素未验证，D2D swap chain 无法用 GetPixel 回读） | Compose 后补一次 `DrawFrame()`，或先 Compose 再 Repaint |
| **A-6** | 现有测试 `win32_presenters_paint_the_surface_colours_in_the_same_order` 是**假测试**：颜色不对时 `SKIP` 而不是 `FAIL`，任何颜色回归都不会变红 | `test_d2d_render_path.cpp:312-316`、`:326-331` | **确认（代码 + 本审计 P6 变异体实证：改坏后该探针只 SKIP）** | 把"颜色不符"改为失败，只把"GetPixel 取不到（CLR_INVALID）"保留为跳过 |
| **A-7** | 指针每移动 1 px 就整屏重绘（1920x1080 = 100% 像素） | `graphics.cpp:366-379`（标记旧/新光标矩形后 `coarse_dirty=true`）→`:547-554`（coarse ⇒ `mark_all_dirty`）。实测 `cursor-dirty.txt` | **确认（实测矩形 + 耗时）**；性能数字归 AI-2 | 不要因指针移动整体 coarse；只标记旧/新光标矩形 |
| **L-1** | 隐患（非当前可见缺陷）：`RecreateBitmap` 依赖 `SelectObject(dc, nullptr)` 去选，而该调用**实际不做任何事**，删除是"延迟删除"侥幸成立；换个 Windows 版本/图形栈可能变成 use-after-free | `window_win32.cpp:1390-1391` 与 `:1411`。证据 `gdi-semantics.txt` P9 `deselected=0`、`dib-lifetime.txt` P13 `object_type=7` | 高（行为已实测）；崩溃后果 **未验证** | 用 `SelectObject(dc, old_stock)` 显式去选，或在拷贝完成后再删除旧位图 |

### 已证伪 / 未复现（不上报为缺陷）
| 候选 | 结论 | 证据 |
|---|---|---|
| GDI 或 DPI 路径 DIB / 连接栏位图泄漏 | **证伪**：40 次 Resize、200 次 Recreate 循环、24 次 D2D Resize，GDI 对象 delta 全为 0 | `gdi-probe-red.txt` P4、`gdi-semantics.txt` P12、`d2d-resource.txt` P7 |
| 首帧 Present 不可见（swap 把首帧丢掉） | **证伪**：P6 `frame_a=255,0,0 frame_b=0,0,255` | `gdi-probe-red.txt` P6 |
| `SelectObject(dc,NULL)` 后删除导致位图内存立即失效 | **证伪**（当前系统上）：删除后旧 bits 仍可读可写、句柄仍是 `OBJ_BITMAP` | `dib-lifetime.txt` P13 |

---

## 1. A-1 双缓冲脏行 + swap → front 不是完整帧（任务 A 的正面回答）

### 1.1 代码路径（逐行）

`src/ui/window_win32.cpp:408-473`：

```
:445  const size_t row_bytes = static_cast<size_t>(dib_w) * 4;
:446  for (int row = y0; row < y1; ++row) {
:447      const size_t offset = static_cast<size_t>(row) * row_bytes;
:448      RgbaToBgra(static_cast<uint8_t*>(back_bits_) + offset + x0*4,   // 只写 back 的脏行
     ...
:452  }
:458  std::swap(front_bitmap_, back_bitmap_);   // 无条件发布
:459  std::swap(front_bits_, back_bits_);
:467  SelectObject(mem_dc_, front_bitmap_);
:468  InvalidateRect(hwnd_, &r, FALSE);
```

`src/ui/window_win32.cpp:951-991`（WM_PAINT）：

```
:970  RECT rc = ps.rcPaint;
:971  if (rc.right <= rc.left || rc.bottom <= rc.top) { rc = 整个 surface; }
:979  SelectObject(mem_dc_, front_bitmap_);
:980  BitBlt(dc, rc.left, rc.top, rc.right-rc.left, rc.bottom-rc.top,
:981         mem_dc_, rc.left, rc.top, SRCCOPY);
```

### 1.2 帧序列推演（F0/F1/F2，脏区不重叠）

设 DIB 内容记号：`B` = 缓冲区（buffer）内容，`R0/R1/R2` = 三个矩形区域，`·` = 初始（全 0）内容。
初始：`front = B0 = [R0·, R1·, R2·, 其余·]`，`back = B1 = 同上`。

| 步 | 动作 | front | back | 屏幕（WM_PAINT 后） |
|---|---|---|---|---|
| F0 | `PresentRect(R0)` 把 R0 转进 **back**，然后 swap | `B1' = [R0=红, 其余·]` | `B0 = [全·]` | 在 WM_PAINT(R0) 后：R0=红 ✔ |
| F1 | `PresentRect(R1)` 把 R1 转进 **back(=B0)**，swap | `B0' = [R0·, R1=绿, 其余·]` | `B1' = [R0=红,…]` | 在 WM_PAINT(R1) 后：**R1=绿，但 R0 从屏幕消失（回到 ·）** ❌ |
| F2 | `PresentRect(R2)` 把 R2 转进 **back(=B1')**，swap | `B1'' = [R0=红, R2=蓝, R1·]` | `B0'' = [R1=绿,…]` | 在 WM_PAINT(R2) 后：R0=红、R2=蓝，但 **R1 消失** ❌ |

关键性质（这就是"撕裂/回退"的根）：**front 永远只等于"最近一帧的脏矩形 + 其它缓冲区里恰好同址的旧像素"**，
它从来不等于完整帧。于是任何一次 WM_PAINT 只要 `rcPaint` 超出"上一条脏矩形"，超出部分就来自
另一个缓冲区——即**再上一帧**（或初始零）的内容。缓冲区每帧交替一次，屏幕就以帧率在
"两个不同代的画面"之间切换 → 这正是"无垂直同步游戏"的撕裂/闪烁观感。

### 1.3 红证（真实窗口，非结构扫描）

探针 `gdi_present_probe.cpp`（P2/P3/P5），构建脚本 `build_gdi_probe.bat`，
运行命令：

```
cmd /c evidence\batch942-audit-a\build_gdi_probe.bat
cmd /c evidence\batch942-audit-a\gdi_present_probe.exe
```

输出（`gdi-probe-red.txt`，`EXIT=1`）：

```
P2 coalesced3: f0_red=255,0,0 f1_green=40,40,40 f2_blue=0,0,255 p2_all_frames_visible=0
P3 stale_repaint: before=255,0,0 after_f0=40,40,40 after_f1=0,255,0 p3_old_frame_survives_repaint=0
P5 full_repaint: sampled=696 mismatched=9 mismatched_f0=9 p5_front_is_a_complete_frame=0
VERDICT red=1 (p1=0 p2=1 p3=1 p4=0 p5=1 p6=0)
```

读法：
- **P2**：三帧（红/绿/蓝，互不重叠）在**一次** WM_PAINT 里提交 → 只有第 1 和第 3 帧在屏，中间帧
  变回背景色 `40,40,40`。这就是上表 F0/F1/F2 推演的实测。
- **P3**：两帧各自单独 `UpdateWindow` 正常显示后，**单独重绘第 0 帧矩形**（等价于窗口被遮挡后暴露），
  第 0 帧的红**回退成背景色**——用户所说"旧改动消失/回退"的像素级复现。
- **P5**：两帧后整窗 invalidate（等价于本地窗口恢复/拖动后的重绘），696 个采样点里 9 个错，
  且**全部落在第 0 帧矩形内**——只有那个区域在前缓冲区里"过期"了。

### 1.4 最小修复方向 + 判别性（已实测）

修复变体 `variants\window_win32_fix2_front_direct.cpp`：脏行**直接转进 `front_bits_`**，删除 swap。

```
cmd /c evidence\batch942-audit-a\build_gdi_probe_variant.bat evidence\batch942-audit-a\variants\window_win32_fix2_front_direct.cpp fix2
cmd /c evidence\batch942-audit-a\gdi_present_probe_fix2.exe
```

`gdi-probe-fix2.txt`（`EXIT=0`）：`P2 all_frames_visible=1`、`P3 old_frame_survives=1`、
`P5 mismatched=0`、`VERDICT red=0`。

变异体 `variants\window_win32_mut2_front_then_swap.cpp`（写 front 之后**又**换回 swap——即"看起来改了但保留发布语义"）：

`gdi-probe-mut2.txt`（`EXIT=1`）：P2/P3/P5 全部 `FAIL: presented background is not on screen`，
`VERDICT red=1 (p2=1 p3=1 p5=1 p6=1)` → 断言有判别力，不是恒绿。

> 说明：另一种等价修复是"脏行仍写 back，但写完后把该脏行 memcpy 到 front"。审计也做了这个变体
> （`variants\window_win32_fixed.cpp`），同样 P2/P3/P5 全绿（`gdi-probe-fixed.txt`），
> 只是每帧多一次脏行拷贝，不如直写 front。两种都能消除缺陷，推荐直写 front。

### 1.5 为什么"远端窗口拖动"最容易命中

`tools/rtsc_gui/main.cpp:4302-4358`：每个渲染周期只调用**一次** `PresentRect`，且
`client.graphics().dirty_region()` 是**包围盒并集**（`include/rtsc/client/graphics.h:129`，
`graphics.cpp:659` 的 `Rect::Union`）。所以一次拖动产生的是"包围盒"级脏区，理论上覆盖被移动窗口的
新旧位置。真正暴露缺陷的是**不是 PresentRect 触发的 WM_PAINT**：

- 本地窗口被拖动/被遮挡后暴露、最小化恢复、`WM_DPICHANGED`（`window_win32.cpp:566` `InvalidateBar`）、
  菜单栏展开收起、主题/圆角切换——这些 `rcPaint` 由 Windows 决定，**不受最后一次 Present 的脏矩形约束**；
- 此时 front 里只有"最后一帧的包围盒"，其余区域来自另一代缓冲区 → 大面积旧帧/黑块闪现；
- 再加上 60 FPS 门限（`main.cpp:3062`、`:4304`）导致相邻两帧内容差异很小但**缓冲区指针每帧交替**，
  视觉上就是高频撕裂。

同时 `graphics.cpp:366-379` 的指针移动会 `mark_all_dirty`（A-7 实测：1 px 移动 → 整屏 100% 脏），
这既掩盖了 A-1（每帧都是全屏帧时 front 恰好是完整帧），又制造了"整体 UI 卡顿"。
**这条正好解释了症状的组合**：一旦用户停止移动指针（例如去拖远端窗口标题栏、切菜单），
不再有全屏脏帧，A-1 立刻显形。

### 1.6 可直接加入 `tests/test_ui.cpp` 的红证断言

```cpp
// Batch942-A-1: the GDI front buffer must be a COMPLETE frame, not "the last
// dirty span". PresentRect() used to convert only the dirty rows into back and
// then swap, so every WM_PAINT whose rcPaint exceeded that span blitted the
// other generation of the buffer. Observed: a red patch survived two frames,
// then an unrelated repaint of its rectangle turned it back to the background.
#if defined(_WIN32)
namespace {
bool PixelAt(HWND hwnd, int x, int y, int* r, int* g, int* b) {
    HDC dc = GetDC(hwnd);
    if (!dc) return false;
    const COLORREF px = GetPixel(dc, x, y);
    ReleaseDC(hwnd, dc);
    if (px == CLR_INVALID) return false;
    *r = GetRValue(px); *g = GetGValue(px); *b = GetBValue(px);
    return true;
}
}  // namespace
#endif

RTSC_TEST(win32_front_buffer_is_a_complete_frame) {
#if defined(_WIN32)
    _putenv_s("RTSC_RENDER", "gdi");
    std::string why;
    auto w = CreateWindow(320, 240, "win32", why);
    if (!w) { SkipTest("win32_front_buffer_is_a_complete_frame", why); return; }
    HWND hwnd = static_cast<HWND>(w->native_handle());
    // Seed a known background and let the startup paints drain.
    w->surface().Fill(40, 40, 40, 255);
    w->Present();
    UpdateWindow(hwnd);
    for (int i = 0; i < 20; ++i) { InputEvent ev; w->PollEvent(ev); Sleep(2); }

    w->surface().FillRect(20, 20, 40, 40, 255, 0, 0, 255);
    w->PresentRect(20, 20, 40, 40);
    UpdateWindow(hwnd);                       // frame 0 painted: red
    w->surface().FillRect(120, 20, 40, 40, 0, 255, 0, 255);
    w->PresentRect(120, 20, 40, 40);
    UpdateWindow(hwnd);                       // frame 1 painted: red + green

    int r = -1, g = -1, b = -1;
    const bool readable = PixelAt(hwnd, 40, 40, &r, &g, &b);
    if (!readable) {   // only "cannot read at all" is a skip, never a wrong colour
        SkipTest("win32_front_buffer_is_a_complete_frame",
                 "window pixel readback unavailable");
        w->Close();
        return;
    }
    CHECK_EQ(r, 255); CHECK_EQ(g, 0); CHECK_EQ(b, 0);   // frame 0 still on screen

    // An unrelated repaint of frame 0's rectangle (=> the reported symptom:
    // the old change disappears because the other buffer is one frame older).
    RECT exposed{20, 20, 60, 60};
    InvalidateRect(hwnd, &exposed, FALSE);
    UpdateWindow(hwnd);
    CHECK(PixelAt(hwnd, 40, 40, &r, &g, &b));
    CHECK_EQ(r, 255); CHECK_EQ(g, 0); CHECK_EQ(b, 0);   // FAILS on the swap design
    CHECK(PixelAt(hwnd, 140, 40, &r, &g, &b));
    CHECK_EQ(r, 0); CHECK_EQ(g, 255); CHECK_EQ(b, 0);
    w->Close();
#else
    SkipTest("win32_front_buffer_is_a_complete_frame", "requires _WIN32");
#endif
}
```

配套的**结构守卫需要同步改写**（现有守卫把 bug 的设计钉死了，修好必红）：

| 现有断言 | 位置 | 处置 |
|---|---|---|
| `CHECK(body.find("static_cast<uint8_t*>(back_bits_)") ...)` | `tests/test_ui.cpp:2588` | 改为断言"转换目标为 front"或"back 与 front 同行内容一致" |
| `CHECK(swap != npos)` + `CHECK(swap > convert)` | `tests/test_ui.cpp:2599-2602` | 删除 swap 要求，改为断言"发布前 front 已含本帧脏行" |
| `CHECK(swap_front_bits != npos)` | `tests/test_ui.cpp:2607-2609` | 同上 |
| `for (int row = y0; row < y1; ++row)` 脏行循环 | `tests/test_present_path.cpp:156` | **保留**（性能契约仍成立） |
| `BitBlt(dc,` / `SelectObject(mem_dc_, front_bitmap_)` | `tests/test_ui.cpp:2634-2640` | **保留**（修复后仍成立） |

变异方案（第 16 条）：把 `RgbaToBgra(..., front_bits_, ...)` 改回 `back_bits_` 并恢复
`std::swap(front_bitmap_, back_bitmap_)` → 上面的 `CHECK_EQ(r,255)` 必须红。已用外部等价探针
验证该变异必红（`gdi-probe-mut2.txt`）。

---

## 2. A-2 缩放/非 1:1 时 bar 永不清除、且不在 present 范围内

### 2.1 代码

`src/client/graphics.cpp:2289-2312`：

```
:2296  const auto clear_if_hit = [&](int bx, int by, int bw, int bh) {
:2297      const int x0 = std::max(bx, cx0);      // ← 被钳在"图像目的地矩形"内
:2298      const int y0 = std::max(by, cy0);
:2299      const int x1 = std::min(bx + bw, cx1);
:2300      const int y1 = std::min(by + bh, cy1);
...
:2305  if (ix0 > 0) clear_if_hit(0, 0, ix0, dst.height());
:2307      clear_if_hit(ix1, 0, dst.width() - ix1, dst.height());
:2309  if (iy0 > 0) clear_if_hit(ix0, 0, ix1 - ix0, iy0);
:2311      clear_if_hit(ix0, iy1, ix1 - ix0, dst.height() - iy1);
```

四条 bar 与 `[cx0,cx1)×[cy0,cy1)`（图像映射后的目的地矩形）**按定义不相交**，
所以 `x0<x1 && y0<y1` 永远不成立 → `FillRect` 一次也不会执行。
注释（`:2293-2295`）声称"bar 只在视图几何变化时变，整帧重绘必然覆盖"——但整帧重绘也在
`clear_if_hit` 里被同一条钳位规则挡掉了。`src/window_win32.cpp` 的窗口 surface 是**跨帧持久**的
（`surface_` 成员，只有 `Resize()` 才重建，`:292-309`），所以 bar 上永远留着上一帧的桌面像素。

`src/client/graphics.cpp:2367`：

```
:2367  *present_out = Rect{cx0, cy0, cx1, cy1};   // 不含 bar
```

即使像素被修好，前端 `main.cpp:4344-4346` 也只上传这块矩形，bar 不会被上屏。

### 2.2 红证（公共 API，`build\ui-main` 真实库）

`letterbox_probe.cpp` / `build_letterbox_probe.bat`：

```
cmd /c evidence\batch942-audit-a\build_letterbox_probe.bat
cmd /c evidence\batch942-audit-a\letterbox_probe.exe
```

`letterbox-red.txt`（`EXIT=1`）：

```
L1 pristine_bars: corner=0,0,0 image=255,0,0 ok=1                      ← 控制组：全新缓冲是黑的
L2 zoom_out: filled_corner=0,0,255 corner=0,0,255 edge=0,0,255 image=0,0,255
             present=[25,25,75,75] bars_cleared=0 present_covers_bar=0 ← 边框仍是旧桌面蓝
L3 zoom_in: present=[12,12,87,87] covers_viewport=0                    ← bar 不在 present 内
LETTERBOX_VERDICT red=1 (control=0 zoom_out=1 zoom_in=1)
```

L2 是"真实序列"：50x50 蓝色桌面先被 2x 渲染铺满 100x100 视口（`filled_corner=0,0,255` 前置成立），
再缩回 100%，整帧重绘（`dirty` = 全源）→ **四条 bar 仍是 `0,0,255`**，黑边不出现。
L1 是对照，证明探针不会误报"纯净实现"。

### 2.3 修复方向 + 判别

`variants\graphics_fix_bars.cpp`：整源脏时无条件清 4 条 bar，并把 `bars_rect` 并进 `present_out`。

`letterbox-fixbars.txt`（`EXIT=0`）：`L2 corner=0,0,0 present=[0,0,100,100]`、`L3 covers=1`。

变异 `variants\graphics_mut_no_present.cpp`（**只修像素、不修 present**——最可能出现的半吊子修复）：

`letterbox-mutbars.txt`（`EXIT=1`）：`bars_cleared=1` 但 `present_covers_bar=0` → 必红。
说明"必须同时修 present"这一条是被断言的，不是靠人眼。

### 2.4 同一根因的第二个受害者：光标

`graphics.cpp:2361` 的 `DrawCursor(dst, vt)` 在 `ScaleSurfaceClipped` 之后无条件执行，会画到
bar 区域（指针在图像外时），但 `present_out`（`:2367`）不含它 → 光标像素写入 surface 却不上屏。
这与 A-2 是同一句 `present_out` 的问题，修复时一并覆盖（`present_out` 应覆盖"本函数实际写过的所有像素"）。

### 2.5 可加入 `tests/test_view.cpp` 的断言

```cpp
// Batch942-A-2: a persistent window surface keeps whatever a previous frame left
// in the letterbox bars. RenderTo must clear them on a whole-source frame AND
// report them so the window can upload them.
RTSC_TEST(graphics_zoom_out_clears_the_letterbox_bars) {
    GraphicsPipeline g(50, 50);
    g.surface().Fill(0x00, 0x00, 0xFF, 0xFF);   // blue desktop
    g.clear_dirty();
    Surface dst(100, 100);                      // persistent window surface
    Rect present(999, 999, -1, -1);
    g.set_zoom(2.0);  g.set_fit(false);         // fills the viewport
    g.RenderTo(dst, Rect{0, 0, 50, 50}, &present);
    g.set_zoom(1.0);                            // zoom out: bars appear
    g.clear_dirty();
    g.RenderTo(dst, Rect{0, 0, 50, 50}, &present);

    uint8_t r=0,gg=0,b=0,a=0;
    CHECK(dst.GetPixel(0, 0, r, gg, b, a));
    CHECK_EQ(r, 0); CHECK_EQ(gg, 0); CHECK_EQ(b, 0);        // FAILS today (0,0,255)
    CHECK_EQ(present.left, 0);                              // FAILS today (25)
    CHECK_EQ(present.top, 0);
    CHECK_EQ(present.right, 100);
    CHECK_EQ(present.bottom, 100);
}
```

变异：把 `fill_bar` 改回 `clear_if_hit` 的钳位写法 → 第一条断言必红（已用外部等价探针验证）。

---

## 3. A-3 D2D → GDI 回退后显示从未画过的 DIB

### 3.1 代码

`window_win32.cpp:423-433`：

```
:423  if (presenter_ != nullptr) {
:428      if (presenter_->Present(surface_, x0, y0, x1 - x0, y1 - y0)) {
:429          ++present_count_;
:430          return;                       // ← GDI front/back DIB 全程不写
:431      }
:432      presenter_.reset();               // 失败后本帧走下面的 GDI 分支
:433  }
```

而 `:979-982` 的 WM_PAINT 从 `front_bitmap_` blit；这个 DIB 自 `RecreateBitmap()` 初始化后
**从未被写过**（因为 D2D 成功路径 return 了）。所以呈现器一失败，屏幕立刻变成全 0 缓冲。

### 3.2 红证（真实窗口 + 注入 Present=false，正是 `window_win32_d2d.h:78` 定义的契约）

为不修改产品代码，用变体 `variants\window_win32_d2d_probe_fail.cpp` 注入
`RTSC_TEST_D2D_FAIL_AFTER=2`（第 2 次 Present 起返回 false）：

```
cmd /c evidence\batch942-audit-a\build_d2d_fallback.bat evidence\batch942-audit-a\variants\window_win32_d2d_probe_fail.cpp fail
set RTSC_TEST_D2D_FAIL_AFTER=2
cmd /c evidence\batch942-audit-a\d2d_fallback_probe_fail.exe
```

`d2d-fallback-red.txt`（`EXIT=1`）：

```
P14 d2d_fallback: far_from_patch=0,0,0 patch=0,255,0
P14 kept_last_frame=0
```

期望 `far_from_patch=255,0,0`（整屏原本是红），实测 `0,0,0`。

### 3.3 修复方向 + 判别

`variants\window_win32_fix3_gdi_fallback.cpp`：失败时把 x0/y0/x1/y1 改成整 DIB 范围（强制整屏重转），
且脏行直写 front（A-1 的修复）。

`d2d-fallback-fix3.txt`（`EXIT=0`）：`far_from_patch=255,0,0 patch=0,255,0 kept_last_frame=1`。

变异 `variants\window_win32_mut3_no_full_fallback.cpp`（删掉"回退时改整屏"那 6 行）：

`d2d-fallback-mut3.txt`（`EXIT=1`）：`far_from_patch=0,0,0` → 必红。

### 3.4 断言（可加入 `tests/test_d2d_render_path.cpp`）

该套件已有真实窗口像素回读的先例（`PaintAndReadCentre`，`:259-289`）。断言要点：
**"颜色不对"必须是 FAIL，不能是 SKIP**（见 A-6）。

```cpp
// Batch942-A-3: after the presenter reports a failure the GDI DIB takes over.
// That DIB was never maintained during the D2D lifetime, so the fallback frame
// must repaint the whole surface or the window shows the initial (zero) buffer.
RTSC_TEST(win32_d2d_fallback_keeps_the_last_frame) {
    // ... 同 d2d_fallback_probe.cpp P14 的序列：
    //   surface=red; Present();  surface patch=green; PresentRect(patch);
    //   整窗 InvalidateRect + UpdateWindow; 读 patch 以外的一点。
    // 期望 255,0,0；当前实现 0,0,0。
}
```

> 说明：D2D 的帧在 DXGI swap chain 里，`GetPixel(窗口 DC)` 看不到；但**回退之后**窗口已经
> 走 GDI（`presenter_` 已被 reset），此时读到的就是 GDI DIB 的内容，所以这个断言在回退后是可靠的。

---

## 4. A-4 / A-5 WM_PAINT 与 PresentRect 交错的两处顺序缺陷

### A-4：Repaint 失败后当次无效区不重绘

`window_win32.cpp:954-988`：

```
:954  if (presenter_ != nullptr) {
:959      if (!presenter_->Repaint(surface_)) {
:960          presenter_.reset();
:961      }
:962  } else if (mem_dc_ != nullptr) {        // ← 本帧已经进不了这个分支
...
:980      BitBlt(dc, ...);
:983  }
:984  if (presenter_ != nullptr) {            // 已 reset → 走 else
:987      PaintConnectionBar(dc);
:988  }
```

`EndPaint` 会把 `ps.rcPaint` 验证为"已绘制"，但该区域实际只画了连接栏（`PaintConnectionBar`
在 bar 隐藏时立即 `return`，`:1320`）→ **整块客户区被标记为干净却没有像素**。
下一次 `PresentRect` 只转它自己的脏区，缺口会一直保留到一次全屏脏帧。

修复：`Repaint` 失败后当帧直接执行 GDI 分支（把 `else if` 改成先判 `presenter_ != nullptr && !Repaint()`
再落到 GDI），并按 A-3 整屏重转。

### A-5：D2D 下 Compose 晚于 DrawFrame 一帧

`window_win32.cpp:959` 先 `presenter_->Repaint(surface_)`（内部 `DrawFrame()` 用**旧** overlay），
之后 `:985` 才 `PaintConnectionBarToDib()` → `presenter_->Compose(...)`；
而 `D2dPresenter::Compose`（`window_win32_d2d.cpp:299-333`）只创建/更新 `overlay_` 位图，
**不调用 `BeginDraw/EndDraw`**（唯一绘制点是 `Present`/`Repaint`，`:241-265`、`:283-297`）。
于是本次 WM_PAINT 画出的连接栏要到"下一次任何帧"才可见；远程会话完全空闲时（无 PresentRect）
连接栏显隐/pin 图标可能一直不变。

修复：`Compose` 之后补一次 `DrawFrame()`（或把 bar 合成挪到 Repaint 之前）。
**像素级验证**：D2D swap chain 不能 `GetPixel` 回读，标 **未验证（W5）**；顺序本身由
`:959` < `:985` 与 `Compose` 无 `EndDraw` 确证。

---

## 5. A-6 现有测试存在"假绿"（第 16 条）

`tests/test_d2d_render_path.cpp:305-332`：

```
:312  if (r != 10 || g != 20 || b != 30) {
:313      std::printf("  SKIP: GDI readback returned (%u,%u,%u); the window is "
:314                  "occluded or off-screen\n", r, g, b);
:315      return;                     // ← 颜色回归 = 跳过，永不失败
:316  }
...
:326  if (dr != 10 || dg != 20 || db != 30) {
:327      std::printf("  NOTE: d2d readback ... is not the window DC's content ...");
:328      // 只打印，不 CHECK
:331  }
```

本审计的 P6 变异体（写 front 后又 swap）实测：该探针的等价逻辑只输出 `SKIP`，退出码仍为 0
（`gdi-probe-mut2.txt` 中 P6 之前的三项因探针自身改成 FAIL 才红）。
**任何"颜色不对 ⇒ 跳过"的分支都是假测试**，必须改成"只有 `GetPixel == CLR_INVALID`（完全读不到）
才跳过，颜色不符即失败"。这条应作为验收门的一部分（否则 A-1/A-3 的回归测试也会被同样手法放过）。

---

## 6. A-7 指针 1 px 移动 = 整屏 100% 重绘（跨范围提示，归 AI-2）

`graphics.cpp:366-379` 标记旧/新光标矩形后 `coarse_dirty = true`；`:547-554` 把任何 coarse 更新
升级为 `mark_all_dirty()`（整个 surface）。实测（`cursor-dirty.txt`）：

```
one_pixel_pointer_move_dirty=[0,0,1920,1080] area=2073600   ← 100% of surface
present_rect=[0,0,1920,1080] area=2073600
FULL_FRAME_RENDER_MS=0.152 (1920x1080, 100% of surface)
```

单帧 0.152 ms 不算高，但它是"每次指针移动"的整屏 resample + 整屏 `RgbaToBgra` + 整屏 `BitBlt`，
在 60 FPS 下持续占 CPU，并与 A-1 相互作用（见 1.5）。修复应把指针移动降级为"旧矩形 ∪ 新矩形"的
矩形脏区，而不是 `mark_all_dirty`。**性能影响的量化归 AI-2**，此处只提供实测数据。

---

## 7. L-1 `SelectObject(dc, nullptr)` 的未定义行为依赖

`window_win32.cpp:1388-1391`：

```
:1388  // Deselect the old bitmaps before deleting them; a bitmap still selected
:1389  // into a DC cannot be deleted.
:1390  SelectObject(mem_dc_, nullptr);
:1391  if (front_bitmap_ != nullptr) DeleteObject(front_bitmap_);
```

实测（`gdi-semantics.txt`）：

```
P9  select_null: before=...400522AB ret=0000000000000000 err=0 after=...400522AB deselected=0
P10 delete_selected_dib: deleted=1 err=0
P11 old_bits_after_delete: read_ok=1 first=0xAB write_ok=1
```

结论：`SelectObject(dc, NULL)` 在本机**什么都没做**（DC 仍持有原位图），`DeleteObject` 返回 TRUE
但删除被**延迟**（句柄仍是 `OBJ_BITMAP`，`dib-lifetime.txt` P13 `object_type=7`，bits 仍可读写）。
因此 `:1411` 的 `memcpy(..., front_bits_, ...)` 目前是侥幸安全，`:1443` 选中新位图时才真正释放旧的。
这不是当前可见缺陷（**崩溃后果未验证**），但注释与事实相反，且依赖未文档化行为。
建议：显式 `SelectObject(mem_dc_, GetStockObject(NULL_BITMAP))` 或"先拷贝、后删除"，并把注释改正。

---

## 8. D 项复核：`rtsc_ui_tests` 的 1 failing test 是不是旧改动残留

**结论：是 batch941 C2 的未完成残留，不是本轮渲染改动引入。**

证据：
1. 失败测试**不在 HEAD**：`git show HEAD:tests/test_ui.cpp` 中搜不到
   `gui_usb_count_uses_confirmed_add_device_event`；`git diff -- tests/test_ui.cpp` 显示
   它是本次工作树**新增的 4 个测试之一**（另 3 个是 batch941-B 的 rebind 测试，均通过）。
2. 失败断言对应的产品行为**确实还没改**：
   - `tools/rtsc_gui/main.cpp:3603` 仍是 `} else if (rdpusb->AddDevice(action.info)) {`（测试第 3 条断言要求它消失 → FAIL）；
   - `tools/rtsc_gui/main.cpp:2762-2763` 构造是 `RdpUsbClient(usb_enumerator.get(), drdynvc.get())`，
     没有 `&usb_provider`（测试第 2 条断言 `construct` → FAIL）；
   - 全文无 `OnDeviceAdded`（测试第 1 条断言 `provider` → FAIL）。
3. 契约要求正是这样：`docs/spec/batch941-rework-contract-2.md:33-46` 规定 GUI 必须用
   provider 的**确认事件**驱动成功计数，不能用 `AddDevice` 返回值；而
   `include/rtsc/channel/rdpusb_client.h` 已经有 `close_failure_count_` 等 C2 改动 →
   **C2 只完成了库侧，GUI 侧未落地**。
4. 运行确认（`ui-tests-baseline.txt`）：

```
FAIL F:\rtsc\tests\test_ui.cpp:3373  provider != std::string::npos
FAIL F:\rtsc\tests\test_ui.cpp:3374  construct != std::string::npos
FAIL F:\rtsc\tests\test_ui.cpp:3383  s.find("else if (rdpusb->AddDevice(action.info))") == std::string::npos
133 tests, 748 checks, 1 failing tests, 3 failed checks
```

最小处置建议（**不动手改，按审计纪律**）：
- **保留这个测试，不要删、不要 Skip**——它是 C2 的正确红门；
- 由 C2 在 `tools/rtsc_gui/main.cpp` 空闲时完成 GUI 侧（provider 队列 + 每帧 drain + 计数来源切换）；
- 验收顺序：C2 完成后该测试转绿，且必须补"变异证明"（把计数改回 `AddDevice` 返回值 → 必红）。
- 同一批次的渲染修复（A-1）会**额外**让 `tests/test_ui.cpp:2588/2599/2607` 变红（见 1.6 表），
  执行 AI 必须同一次提交里改写这三条结构守卫，否则 u_i 套件会从"1 failing"变成"2 failing"。

---

## 9. 影响范围与回归（当前工作树）

已运行的套件（`build\ui-main`，Release）：

| 套件 | 结果 |
|---|---|
| `rtsc_ui_tests` | 133 tests, 748 checks, **1 failing（C2 残留）** |
| `rtsc_present_path_tests` | 3 tests, 12 checks, 0 failing |
| `rtsc_d2d_render_path_tests` | 7 tests, 69 checks, 0 failing |
| `rtsc_view_tests` | 72 tests, 7607 checks, 0 failing |
| `rtsc_graphics_tests` | 161 tests, 1778 checks, 0 failing |
| `rtsc_surface_tests` | 20 tests, 945 checks, 0 failing |

结论：**现有测试全绿（除 C2 残留）却仍然有 A-1/A-2/A-3 三个用户可见缺陷** →
测试覆盖缺口在"真实窗口多帧像素一致性"和"跨帧持久 surface 的 bar"两处，
新的红门必须补在这两个位置（1.6 / 2.5 / 3.4）。

修复后**受影响套件**（执行 AI 必须跑，不必全量）：
- `src/ui/window_win32.cpp` → `rtsc_ui_tests`、`rtsc_present_path_tests`、`rtsc_d2d_render_path_tests`
- `src/client/graphics.cpp` → `rtsc_view_tests`、`rtsc_graphics_tests`
- 不涉及协议/通道，无需跑其它套件。

---

## 10. 可供执行 AI 直接使用的复现命令

```bat
:: A-1 基线红证（真实窗口）
cmd /c evidence\batch942-audit-a\build_gdi_probe.bat
evidence\batch942-audit-a\gdi_present_probe.exe   & :: exit 1

:: A-1 修复变体 / 变异体
cmd /c evidence\batch942-audit-a\build_gdi_probe_variant.bat evidence\batch942-audit-a\variants\window_win32_fix2_front_direct.cpp fix2
evidence\batch942-audit-a\gdi_present_probe_fix2.exe   & :: exit 0
cmd /c evidence\batch942-audit-a\build_gdi_probe_variant.bat evidence\batch942-audit-a\variants\window_win32_mut2_front_then_swap.cpp mut2
evidence\batch942-audit-a\gdi_present_probe_mut2.exe   & :: exit 1

:: A-2 基线 / 修复 / 变异（公共 API）
cmd /c evidence\batch942-audit-a\build_letterbox_probe.bat
evidence\batch942-audit-a\letterbox_probe.exe          & :: exit 1
cmd /c evidence\batch942-audit-a\build_letterbox_variant.bat evidence\batch942-audit-a\variants\graphics_fix_bars.cpp fixbars
evidence\batch942-audit-a\letterbox_probe_fixbars.exe  & :: exit 0
cmd /c evidence\batch942-audit-a\build_letterbox_variant.bat evidence\batch942-audit-a\variants\graphics_mut_no_present.cpp mutbars
evidence\batch942-audit-a\letterbox_probe_mutbars.exe  & :: exit 1

:: A-3 基线 / 修复 / 变异（D2D 失败注入）
cmd /c evidence\batch942-audit-a\build_d2d_fallback.bat evidence\batch942-audit-a\variants\window_win32_d2d_probe_fail.cpp fail
set RTSC_TEST_D2D_FAIL_AFTER=2
evidence\batch942-audit-a\d2d_fallback_probe_fail.exe & :: exit 1
(修复/变异版构建命令见 §3.3，exe 后缀 fix3 / mut3)
```

---

## 11. 反思（第 3 条，覆盖全程）

**检查项 / 结论 / 偏差 / 纠正 / 证据位置**

1. *检查项*：A 项必须先给"逐帧像素归属"而不是只给代码索引。
   *结论*：1.2 用表格逐缓冲推演 F0/F1/F2，1.3 用真实窗口复现了表中第 2、3 行。
   *偏差*：最初只做了 P2（单次 WM_PAINT 合并），未考虑"A 是否只在合并时出现"——
   若只合并才触发，真实 GUI 每帧一次 Present 就不会命中，结论会失真。
   *纠正*：补 P3（两帧正常显示后单独重绘旧矩形）与 P5（整窗恢复），把触发条件从"合并"扩展到
   "任何非 PresentRect 发起的 WM_PAINT"，并在 1.5 里用 `main.cpp` 的渲染门限解释为何拖动/菜单/DPICHANGED
   是真实触发点。*证据*：`gdi-probe-red.txt` P2/P3/P5。

2. *检查项*：P6 原设计（"Present 后立刻读像素"）能否判别 swap 缺陷。
   *结论*：不能。首帧时 back 恰好是"上一帧"，全屏 Present 后 front=新帧，P6 恒绿。
   *偏差*：我一度把 P6 当成判别器，若据此下结论会得出"swap 无害"的错误判断。
   *纠正*：P6 降级为"控制组"，判别交给 P2/P3/P5；并在变异体上验证 P6 在"写 front 又 swap"
   的变体下才红（`gdi-probe-mut2.txt` P6=1）。*教训*：判别器必须先在**已知错误实现**上跑出红。

3. *检查项*：探针自身是否会把"失败"误判为"跳过"（本仓库已有先例 A-6）。
   *结论*：我的第一版 P2/P3/P5 在"种子帧颜色不对"时打印 `SKIP` 并返回 2，变异体因此被判为"跳过=非红"。
   *偏差*：这正是本报告第 5 节批评的假绿手法，我自己差点犯。
   *纠正*：把 `SeedBackground` 改为三态（0=成功/1=颜色不符=失败/2=完全读不到=跳过），
   重跑后变异体输出 `P2/P3/P5 FAIL`、`VERDICT red=1`。*证据*：`gdi-probe-mut2.txt`。
   *教训*：审计探针与产品测试必须用同一标准——"错值=红，读不到=跳过"。

4. *检查项*：A-2 最初用"哨兵色预填 dst"证明 bar 不清，结果与真实窗口不符。
   *结论*：真实窗口 surface 是**跨帧持久**的，哨兵色场景（全新零缓冲）下 bar 恰好是黑的，
   探针显示"没问题"（假绿）。
   *偏差*：初版 L1 得出 `bars_black=1`，若据此收工会漏掉真实缺陷。
   *纠正*：改成"先 2x 铺满、再缩小"的真实序列（L2），并保留"纯净缓冲"作为对照 L1；
   修复后 L1 仍绿、L2/L3 才转绿。*证据*：`letterbox-red.txt` 与 `letterbox-fixbars.txt` 的 L1 恒为 ok=1。

5. *检查项*：D 项是否本轮引入。
   *结论*：不是。测试不在 HEAD、产品三处锚点均未改、契约文件明确要求 provider 确认事件。
   *偏差*：曾想直接把它归为"工作树脏"，但那会掩盖"它是正确红门"这一点，误导执行 AI 删测试。
   *纠正*：给出"保留 + 由 C2 完成 + 补变异"的处置，并额外提示 A-1 修复会新增 3 条结构守卫失败。
   *证据*：§8 的 git 与源码行引用。

6. *检查项*：报告是否只凭猜测。
   *结论*：A-1/A-2/A-3/A-7 均有可执行红证与变异判别；A-4/A-5 是代码路径 + 顺序证据，
   其中 A-5 的**像素后果**明确标 W5（D2D swap chain 不可回读）；L-1 的崩溃后果标 W5。
   *偏差*：A-4 一度想用像素证明，但 D2D 回读不可用，会变成伪证。
   *纠正*：A-4 改为与 A-3 同源归并、只给路径证据，不虚构像素。

**不足**：未能取得"用户在真实 RDP 会话中拖动远端窗口"的现场录像/逐帧截图，
因此"拖动远端窗口"与"A-1 + A-7 组合"的对应关系是基于代码与阈值推演（1.5），
属于**强推断**而非现场观测；这需要执行阶段用真实会话 + `fps:` 行（`main.cpp:4376-4383`）
的 `dirty WxH` 与 `present ms` 交叉验证。

---

# 12. 第二轮交汇补充（R9-R16 / §8 裁决 · 证据分层）

## 12.1 证据等级（严格按「未实证不报缺陷」）

| 探针 | 产品代码 | 修复变体 | 变异体 | 定性 |
|---|---|---|---|---|
| P15（A-1 稳态触发） | RED `C_top_strip: before=255,0,0 after=40,40,40 strip_kept_frame=0` | — | — | **产品缺陷** |
| P18（§8#11） | RED `painted=58 outside_present=58 present=[10,10,15,15] first_outside=(61,62)` | GREEN `outside_present=0 present=[10,10,72,79]` | RED 58/58 | **产品缺陷**，闭环完整 |
| P16（N4 multimon） | `coarse_masked=1 dirty_covers_painted=1`（掩盖） | 去coarse RED `dirty=[0,0,112,119] painted_box=[901,102,908,117] offset=801` | — | **非当前缺陷**（R6 前置） |
| P17（N5 热点） | `coarse_masked=1`（掩盖） | 去coarse RED `dirty=[100,60,156,96] painted_box=[97,57,102,62] offset=(-3,-3)` | 去热点 RED | **非当前缺陷**（R6 前置） |

文件：`steady-cursor-baseline.txt`、`-p18fix.txt`、`-p18mut.txt`、`-nocoarse.txt`、`-r6fix.txt`、`-r6mut.txt`、`fit-budget-5runs.txt`。

P18 ROOTCAUSE：`graphics.cpp:2361` `DrawCursor(dst, vt)` 在 `ScaleSurfaceClipped` 之后无条件绘制，而 `:2367` `present_out` 只由映射脏区计算 → 光标像素落在上传矩形之外，窗口永不更新它们，表现为空闲视图上的残影。
P18 方案：把光标包围盒（含 hotspot 偏移）并入 `present_out`；变异（删该并集）实测回红。

## 12.2 R9 措辞缺陷（不可通过）

`vt.width=lround(sw*scale)` 后若按既有做法重算 `scale_x=width/src_w`，实测 1815/1920=0.9453125 vs 1021/1080=0.94537037 → 误差 **6.13e-5**，超出 `1e-9` 五个数量级。
修正：宽高比误差只允许按 `vt.scale_x` / `vt.scale_y`（double）计算，禁用取整后的 width/height。

## 12.3 R11 / R12 / R16 判据缺陷

- R11 `<2000 px`：12x19 箭头成立（并集 240），64x64 指针 4160、大指针 384 时 147,840 → 必须改为相对指针尺寸的判据。
- R12 `<3x` 单矩形下**数学不可达**：两个 64x64 相距 1920x1080 的包围盒就是整屏（1.98 Mpx），touched=8192，比值恒 ~242x。达标需 `dirty_region()` 改多矩形（波及 `graphics.h:129`、`main.cpp:4302-4358`）。建议本轮 defer，单列后续契约。
- R16「创建次数=0」不可直接观测：改为连续 N 次 WM_PAINT 后 `GetGuiResources(GR_GDIOBJECTS)` delta==0 + `PaintConnectionBar` 内无 `CreateSolidBrush` 的结构守卫。

## 12.4 §8#3 的测试钩子冲突

`d2d_fallback_paints_current_frame` 要求确定性触发 D2D 失败，而 D3D 设备丢失不可控。本审计 P14 使用的是产品文件的**行为副本**（`variants\window_win32_d2d_probe_fail.cpp` 读 `RTSC_TEST_D2D_FAIL_AFTER`），严格讲不是「产品代码路径」。
需 owner 裁决：允许产品内置受控注入点，或接受变体探针作为该条证据。

## 12.5 R14 实测裁决（反驳「等比即达标」）

5 次同机运行的 `ScaleSurfaceClipped`（等比）与 `RenderTo`（现独立轴）：

| 几何 | 等比 fit（area） | 现 fit | 结论 |
|---|---|---|---|
| 1920x1080→1904x1021 | 中位 22.75 ms（136%），最小 21.97（131%） | 21.68–33.73 ms | **等比仍不达标** |
| 2560x1440→2544x1381 | 中位 38.60 ms（231%） | 37.5–62.1 ms | 差距巨大 |
| 1280x1024→1904x1021 | 中位 22.93 ms | 中位 10.56 ms | 等比**慢 2.17x**（反向） |

机制（推断，耗时差支持）：现 fit 的 x 轴 1.4875 为放大、`uniform_count==1`，命中 `resample.cpp:399` 单 tap 快速路径；等比 0.945–0.997 两轴皆非单 tap，落 `:497` 通用双轴路径。
结论：R14 在 N1+N2 后仍不达标；须扩大范围做快速路径/SIMD，或下调判据并禁止宣称 60 FPS。

## 12.6 测试契约改写清单

保留改语义：742、938、1286、1376、1351、1308、839、1402。
保留不动：809（正方形等比仍填满）、900（按公式核算仍成立，需复核）。
删除/反转（nearest→bilinear）：269、628、598；563 需逐一核对。
新增：等比+黑边、双线性中间值、dirty 非整屏负向守卫。
未逐行读、需执行 AI 核对：563、653、671、1308、1356、1402 的完整断言体。

## 12.7 与 AI-2 的分歧

1. R14 定性：AI-2 由 scale 数值推断「等比大幅减少混合缩放」；本审计给出同函数 5 次实测，证明耗时未降且 1280x1024 反向变慢 2.17x。以实测为准。
2. N4/N5 定性：AI-2 报「确认缺陷」；本审计实测产品端 `coarse_masked=1`，按门禁当前不可观测，只能定性为 R6 修复前置。属证据等级分歧，非事实分歧；修 R6 必须同批修二者。

## 12.8 待裁决

1. §8#3 是否允许产品内置失败注入钩子；
2. R14 扩大范围 or 下调判据；
3. R12 是否确认本轮 defer（需脏区 API 变更）。
