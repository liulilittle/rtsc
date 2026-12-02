# REVIEW-E3 —— E3（渲染管线：黑边/脏区/性能）复核报告 · AI-1

复核时间：2026-12-02 02:0x–02:2x
被复核交付：`evidence/batch942-exec-w3/report.md`（E3 执行，会话 ses_dcd928cc4ffefehrnEnn32YrqW）
我的写域：`evidence/batch942-audit-a/review-e3/**`（未写 src/include/tests/tools）

---

## 0. 结论摘要

| 项 | 结论 | 证据 |
|---|---|---|
| 写域合规 | 通过（未越界） | 见 §1 |
| E3 自报数字 | graphics/present/view/surface/client/d2d 全部复现 | 见 §2 |
| ui 套件数字 | **E3 报告 140/812/2 fail 已过时**；现测 140/814/**0** | 见 §2.2 |
| 断言判别性（8 项变异） | 8/8 全红 | 见 §3 |
| **缺陷 D-E3-1** | **cap 测试自指实现常量 → 变异存活（假测试）** | 见 §4 |
| §E#14 名称缺失 | 非缺陷：被 `view_choose_resample_covers_every_axis_combination` 覆盖且具判别性 | 见 §5.1 |
| §E#8a 名称缺失 | 非缺陷：由 present/painted/cursor-clip 三条行为测试联合覆盖 | 见 §5.2 |
| §E#2/#3 名称缺失 | **未验证**（属 E1 域，本报告只记录，不下结论） | 见 §5.3 |

**总体：E3 交付主体成立；发现 1 处必须修复的假测试（D-E3-1），位于 E3 写域 `tests/test_graphics.cpp`。**

---

## 1. 写域合规

E3 声明写域：`src/client/graphics.cpp`、`include/rtsc/client/graphics.h`、`tests/test_graphics.cpp`、`tests/test_present_path.cpp`。

[BASH: git diff --name-only] 中与 E3 相关且被修改的正是上述 4 个文件；其余 CHANGED 文件分属 E1（src/ui/*）、E2（src/client/view.cpp, resample.*, view.h, test_view.cpp）、E4（tools/rtsc_gui/main.cpp）与他域并行工作。未见 E3 触碰自身写域外文件。

基线哈希（复核开始时刻）落盘：`review-e3/baseline-hashes.tsv`
```
2DC336FE…2155E2  2026-12-02 01:59:02  src\client\graphics.cpp
29774EB7…6B524AC6  2026-12-02 01:05:59  include\rtsc\client\graphics.h
C20F58AE…1634C346E  2026-12-02 01:52:23  tests\test_graphics.cpp
A3662914…092100D6  2026-12-02 01:13:15  tests\test_present_path.cpp
```
复核结束时 `graphics.cpp` SHA256 仍为 `2DC336FE…2155E2`，**我的全部变异均在 evidence 副本上进行，工作树零改动**。

---

## 2. E3 自报数字复现

### 2.1 新鲜度前置（教训：exe 必须比 lib 新）

```
[BASH] rtsc_graphics_tests.exe mtime = 01:59:07 ; graphics.cpp.obj = 01:59:07 ; rtsc_client.lib = 01:59:07
       FRESH(exe>src) = True
[BASH] rtsc_present_path_tests.exe mtime = 01:45:35 > rtsc_ui.lib 01:43:35 -> FRESH = True
```

### 2.2 各套件实测

| 套件 | E3 自报 | 我实测 | 一致 |
|---|---|---|---|
| rtsc_graphics_tests | 176 tests / 6552 checks / 0 fail | `176 tests, 6552 checks, 0 failing tests, 0 failed checks` | ✔ |
| rtsc_present_path_tests | 5 / 22 / 0 | `5 tests, 22 checks, 0 failing tests, 0 failed checks` | ✔ |
| rtsc_view_tests | 79 / 7889 / 0 | `79 tests, 7889 checks, 0 failing tests, 0 failed checks` | ✔ |
| rtsc_surface_tests | 20 / 945 / 0 | `20 tests, 945 checks, 0 failing tests, 0 failed checks` | ✔ |
| rtsc_client_tests | 59 / 335 / 0 | `59 tests, 335 checks, 0 failing tests, 0 failed checks` | ✔ |
| rtsc_d2d_render_path_tests | 7 / 69 / 0 | `7 tests, 69 checks, 0 failing tests, 0 failed checks` | ✔ |
| rtsc_ui_tests | 140 / 812 / **2 fail** | `140 tests, 814 checks, 0 failing tests, 0 failed checks` | **E3 数字过时** |

ui 差异说明（重要，避免误判 E3 虚报）：
```
[BASH] my-ui.txt -> 140 tests, 814 checks, 0 failing tests, 0 failed checks
[BASH] exe=01:43:36 > ui.lib=01:43:35 -> FRESH
```
E3 报告时 `win32_front_buffer_is_a_complete_frame`（E1 A-1）与 `gui_usb_count_uses_confirmed_add_device_event`（E2 C2）尚未收口；E3 报告时间点 02:00:03，而我实测已在两者修复之后。**结论：E3 未虚报，是时间差。同时 E1/E2 的两条失败现已转绿。**

### 2.3 fit_frame_under_16_7ms 稳定性（E2 遗留疑虑一并收口）

```
[BASH] 5 次独立运行 -> 5×"176 tests, 6552 checks, 0 failing"
```
该断言具备判别性（见 §3 M5：强制串行后 3 条 `median < 16.7` 红），属**真实性能门**而非恒绿断言。仍标注：**时间敏感（依赖机器负载），非缺陷，但属环境风险**（W5 未验证：目标机/低核数机器）。

---

## 3. 断言判别性：8 项变异实证（先红）

方法：`src/client/graphics.cpp` 原文复制到 evidence → 定点改坏 → 单独 `cl /W4 /WX` 编译（全绿）→ `lib /remove` + `lib` 重插 → 用**未改动的测试 obj** 重链接 → 运行。

工具链自校准（关键，防"工具本身导致红"）：
```
[BASH] 未改动副本 graphics_control.cpp 编译 -> COMPILE_EXIT=0
[BASH] control 链接 -> LINK_OK, 运行 -> CONTROL_EXIT=0, 176 tests/6552 checks/0 fail
[BASH] 复跑 control -> CONTROL_EXIT2=0, 176/6552/0
```

| ID | 变异（改坏的判定） | 结果 | 变红的断言 |
|---|---|---|---|
| M1 | A-2 左黑边只清 1px（`ix0`→`1`） | **exit=1**，2 tests / 5 checks 红 | `test_graphics.cpp:1296 sentinels==0 (got 48)`、`:7267 same`×4 |
| M2 | `presented` 只报 painted（去掉整视口） | **exit=1**，3 tests / 6 checks 红 | `:1307-1310 present.left/top/right/bottom`、`:1341 missed==0 (got 192)`、`:6212` |
| M3 | H2 指针脏区用 raw 坐标（去 origin/hotspot） | **exit=1**，2 tests / 7 checks 红 | `:1666 d.right>=150+12`、`:1674`、`:1677`、`:1740-1743 d.left/top/right/bottom` |
| M4 | 合并阈值放宽 1000× | **exit=1**，5 tests / 14 checks 红 | `:1459/:1466/:1491/:1499/:1535/:1536/:1575/:1581/:1601` |
| M5 | R14 并行分带禁用（阈值 2^40） | **exit=1**，1 test / 3 checks 红 | `:7349 median < 16.7` ×3 |
| M6 | R15 pan 传 0（丢平移） | **exit=1**，1 test / 3 checks 红 | `:7183 corner.x==-16 (got -8)`、`:7184`、`:7190` |
| M7 | cursor 不裁剪到 present | **exit=1**，1 test / 1 check 红 | `:1397 missed==0 (got 104)` |
| M8 | R14 分带漏一行（`y1 - 1`） | **exit=1**，1 test / 17 checks 红 | `:7267 same`×17（逐位不一致） |

`mut/MUTATION-SUMMARY.txt` 为机器可读汇总。

—— **E3 的实现侧（graphics.cpp）对上述 8 个关键判定全部可判别，无假绿。**

---

## 4. 缺陷 D-E3-1：`dirty_regions_cap_at_eight` 自指实现常量 → 变异存活

### ① 查问题（探针先于结论）

```
[BASH] probe/M9.cpp:719 -> "if (dirty_regions_.size() < 3) {"    （kMaxDirtyRegions 8 → 3）
[BASH] 旧测试 × M9 -> M9 exit=0  176 tests, 6552 checks, 0 failing tests, 0 failed checks
[BASH] 复跑       -> M9_EXIT2=0 176 tests, 6552 checks, 0 failing tests, 0 failed checks
```
**改坏 cap=8 → 3，测试仍全绿（连续两次）。** 按门禁第 8 条：改坏仍绿即假测试。

### ② 根因

`/ROOTCAUSE`：
```
[READ: tests/test_graphics.cpp:1598]  CHECK(g.dirty_regions().size() <= GraphicsPipeline::kMaxDirtyRegions);
[READ: tests/test_graphics.cpp:1600]  CHECK(g.dirty_regions().size() <= GraphicsPipeline::kMaxDirtyRegions);
[READ: tests/test_graphics.cpp:1601]  CHECK(g.dirty_regions().size() >= 2);
[READ: include/rtsc/client/graphics.h:137] static constexpr size_t kMaxDirtyRegions = 8;
```
断言的**上界取自被测实现自己导出的常量**（自指）。把 `graphics.cpp` 的 cap 硬编码改成 3 后，`kMaxDirtyRegions` 仍是 8，`size()<=8` 恒成立；`size()>=2` 恒成立 → 三条断言全部失去判别力。测试名却叫 "cap_at_eight"，名不符实。

### ③ 方案（已在 evidence 验证红/绿两态）

最小修复：把上界钉成字面量 `8`，并要求 10 个远距 update 后**恰好落在 8**。

```
旧：
        CHECK(g.dirty_regions().size() <= GraphicsPipeline::kMaxDirtyRegions);   // 循环内
    }
    CHECK(g.dirty_regions().size() <= GraphicsPipeline::kMaxDirtyRegions);
    CHECK(g.dirty_regions().size() >= 2);

新：
        CHECK(g.dirty_regions().size() <= size_t{8});                            // 循环内
    }
    CHECK_EQ(g.dirty_regions().size(), size_t{8});
```

验证（先红后绿，均在 evidence 副本）：
```
[BASH] 修复版测试 × 正确实现 -> FIX_CONTROL_EXIT=0, 176 tests, 6551 checks, 0 failing   （绿）
[BASH] 修复版测试 × M9(cap=3) -> FIX_VS_M9_EXIT=1
        FAIL test_graphics_fix.cpp:1600  g.dirty_regions().size() == size_t{8} (got 3, want 8)   （红）
[BASH] 旧版测试 × M9(cap=3)   -> exit=0  176/6552/0                                        （存活，对照）
```
⇒ 修复后该断言**具备判别性**；check 数由 6552 → 6551（少一条冗余 CHECK，多一条精确 CHECK_EQ）。

依据：10 个 8x8 远距 update（x=40+i*180，间距 172）两两不相交，且 `u_area*4 <= (a_area+r_area)*5+1` 不成立（1440*4=5760 > 128*5+1=641），不发生合并；到达 cap 后走"最便宜对合并"路径 → 稳定收敛到 8。字面量 8 与 H3 契约 `kMaxDirtyRegions=8` 一致（契约 L42 要求 N 个 Rect，L106-118 要求消费方按 `dirty_regions()` 逐矩形重绘）。

### ④ 协商盖章（待办）

- 缺陷位于 **E3 写域** `tests/test_graphics.cpp:1598-1601`。
- 我无该文件写权，**已 relay 给 E3 执行修复**，并请其修复后自跑 `rtsc_graphics_tests`（应 176/6551/0）+ 我方复验 M9 变异必须红。
- 该缺陷不阻塞 E3 其他结论（implementation 侧 8/8 判别性成立）。

---

## 5. "断言名缺失"逐条判别（先证伪再用）

### 5.1 §E#14 `fit_downscale_uses_area_and_1to1_uses_exact`

`git grep` 无同名测试。做**判别探针 P-A**：把 `ChooseResample` 的 1:1 分支改成 `kBilinear`（破坏 exact），看是否变红。

```
[BASH] probe/PA-compile -> COMPILE_EXIT=0
[BASH] 链接 view 套件 (linkmut-generic.bat) -> LINK_OK
[BASH] 运行 -> PA_EXIT=1
  FAIL test_view.cpp:386  ChooseResample(vt, 16, 8) == Resample::kExact
  FAIL test_view.cpp:665  ChooseResample(MakeVT(c.sw,c.sh,c.dw,c.dh), c.sw, c.sh) == c.want
  FAIL test_view.cpp:673  ChooseResample(centred, 4, 4) == Resample::kExact
  FAIL test_view.cpp:2344 best < c.budget_ms   ×2
  79 tests, 7889 checks, 3 failing tests, 5 failed checks
```
`test_view.cpp:646 view_choose_resample_covers_every_axis_combination` 的表驱动用例显式覆盖
`{8,8,8,8,kExact}`（1:1→exact）、`{8,8,4,4,kArea}/{8,8,4,8,kArea}/{8,8,4,16,kArea}`（缩小→area），
且该测试**具备判别性**（P-A 红）。
⇒ **结论：非缺陷。§E#14 的语义已被等价测试覆盖，仅测试名与契约用词不同。**
（注：这是 E2 写域文件，此处只作覆盖性判定。）

### 5.2 §E#8a `render_draws_inside_present`

无同名测试。但同一语义被三条**行为**测试覆盖，并由变异证明可判别：
- `present_rect_covers_every_painted_pixel`（`test_graphics.cpp:1313`）：任何偏离 sentinel 的像素必须在 present 内 → M2 红于 `:1341 missed==0 (got 192)`。
- `render_cursor_pixels_are_inside_present`（`:1349`）：光标像素必须在 present 内 → M7 红于 `:1397 missed==0 (got 104)`。
- `letterbox_bars_cleared_and_presented`（`:1275`）：present 必须覆盖图像+四黑边 → M1/M2 红。

⇒ **结论：非缺陷。§E#8a 由三条行为断言联合覆盖，且均具判别性。**

### 5.3 §E#2 `d2d_fallback_paints_current_frame` / §E#3 `d2d_colour_mismatch_fails_the_test`

`tests/` 下无同名测试。最接近的是 `test_ui.cpp:2867 win32_d2d_failure_repaints_the_whole_dib`，
但它是**源码文本守卫**（`ReadWin32Source()` + `find("ConvertWholeSurfaceToDib();")`），不是行为探针：
```
[READ: tests/test_ui.cpp:2886-2892] body.find("ConvertWholeSurfaceToDib();", reset) / find("InvalidateRect(hwnd_, &full, FALSE);", ...)
```
我曾尝试对 `window_win32.cpp` 做行为变异探针（删除 `ConvertWholeSurfaceToDib();`），编译失败：
```
[BASH] probe/PB-compile -> COMPILE_EXIT=2
  win32_PB.cpp(1006): error C2065: "rc": 未声明的标识符
```
（原因：该调用点在同一作用域链上被后续代码依赖，删除后变量不可见；需更精细的手术式变异，如仅把调用改为 `(void)0;`——本轮未完成。）

⇒ **§E#2/#3：标注【未验证】，不下缺陷结论。** 归属 E1 域（`src/ui/window_win32_d2d.cpp`、`tests/test_ui.cpp`），
本报告仅记录"契约名在测试中不存在 + 现有覆盖是文本守卫而非行为守卫"这一事实，交由主代理决定是否要求 E1 补行为探针。

---

## 6. 已核对的其他 E3 声明

| E3 声明 | 核对方式 | 结果 |
|---|---|---|
| `clear_if_hit` 已删除 | `git grep` | `[BASH]` 仅 `tests/test_present_path.cpp:184 CHECK(src.find("clear_if_hit") == npos)`（反向守卫），`src/` 零匹配 ✔ |
| `kMaxDirtyRegions=8` 存在 | `[READ: include/rtsc/client/graphics.h:137]` | ✔ |
| R5 已接入上屏路径（非死代码） | `[READ: tools/rtsc_gui/main.cpp:4414-4441]` | ✔ 逐矩形 `RenderTo`+`PresentRect`；空集回退包围盒 |
| R14 `thread_local` 前提成立 | `[BASH]` resample.cpp:182/451/452/529/530/605/658 共 7 处 `static thread_local` | ✔ 分带无共享 scratch |
| R14 串行阈值 128×128 | `[READ: src/client/graphics.cpp:2457,2463]` | ✔ |
| H2 指针脏区用 draw-space | `[READ: src/client/graphics.cpp:397-403]` `pointer_x_ - origin_x_ - hot_x` | ✔ 与 DrawCursor 一致 |
| 全源帧才清黑边 | `[READ: src/client/graphics.cpp:2436-2448]` | ✔ 四个 FillRect 在 `if (full_source_frame)` 内 |

---

## 7. 反思（先于结论，覆盖全程）

**检查项**：写域 / 新鲜度 / 数字复现 / 8 变异判别 / 名称缺失 4 条 / 契约声明逐条 / 稳定性。

**偏差与纠正**：
1. 我第一版 `linkmut-generic.bat` 用套件名拼测试 obj（`rtsc_view_tests.cpp.obj`），实际是 `test_view.cpp.obj`，导致 `LNK1181`。**纠正**：改为显式传测试 obj 路径，重链即 `LINK_OK`。—— 教训：工具缺陷会伪装成"测试不存在"，必须先自校准工具链（本轮已用 control 副本证明链路本身不改结果）。
2. 我一度只靠 `git grep` 就准备把 §E#14 记为"断言缺失"。**纠正**：改为做 P-A 判别探针，用红证证明语义已被等价测试覆盖，避免误报。
3. E3 报 `ui 140/812/2 fail` 与我实测 `140/814/0` 冲突。**纠正**：核时间戳（exe 01:43:36 > ui.lib 01:43:35 = FRESH）与修复时间线，判定为时间差而非虚报，未据此扣分。
4. **未完成**：§E#2/#3 的行为探针（PB 编译失败 C2065）。已在 §5.3 如实标注【未验证】，不冒充结论。

**教训**：本轮的假测试（D-E3-1）**只能靠变异发现**——它是"测试里引用实现常量"这种最隐蔽的自指形态，读代码时看起来完全合理。继续坚持"每个断言都必须有一次改坏后变红的实证"，不接受"测试通过即覆盖"。

---

## 8. 证据索引（均在 evidence/batch942-audit-a/review-e3/）

- `baseline-hashes.tsv` — 复核起点 SHA256+mtime
- `my-graphics.txt` / `my-present.txt` / `my-ui.txt` / `my-rtsc_view_tests.txt` / `my-rtsc_surface_tests.txt` / `my-rtsc_client_tests.txt` / `my-rtsc_d2d_render_path_tests.txt`
- `stab-1..5.txt` — `fit_frame_under_16_7ms` 5 次稳定性
- `mut/` — M1–M7 变异体（`.cpp/.obj/.exe` + `*-run.txt` + `MUTATION-SUMMARY.txt`）、`graphics_control.*`（工具链自校准）、`linkmut.bat`
- `probe/` — P-A（§E#14 判别）、M8（分带漏行）、M9（cap 存活）、`test_graphics_fix.cpp/.obj`、`fix_control-run.txt`（绿）、`fix_vs_M9-run.txt`（红）、`linkmut-generic.bat`、`PB-compile.log`（C2065 失败记录）
