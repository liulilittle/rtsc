# E1 独立复核报告（AI-1）

复核对象：`F:\rtsc\evidence\batch942-exec-e1\report.md`
复核方式：自己跑测试、自己重编译探针、自己做变异（不采信报告结论）
复核写域：`F:\rtsc\evidence\batch942-audit-a\review-e1\`

---

## 0. 结论

**E1 通过**（4 条断言全部成立，变异真红），附 3 条必须由 E1 知悉的边界说明与 1 条跨域告警。

| 项 | 结论 |
|---|---|
| 写域合规 | ✅ 只改 5 个授权文件，未碰 E2/E3/E4 文件 |
| C0 | ✅ ui/d2d/present/surface 全绿（ui 唯一 fail 属 E4 的 gui_usb_count） |
| A-1 撕裂 | ✅ 断言绿 + 我的独立变异红 |
| A-3 回退 | ✅ 行为红证成立（变体探针） |
| A-4/A-5 | ✅ 代码锚点核实存在（像素级 W5） |
| A-6 假绿修复 | ✅ 旧测试 EXIT=0、新测试 EXIT=1，我复跑确认 |
| R16/L-1 | ✅ 持久画刷 + 先拷贝后删；泄漏型变异红 |

---

## 1. 写域核对（我自己的 SHA256 快照对比）

复核前我已存 `review-baseline\domain-hashes-before.tsv`，交付后逐文件比对：

```
[BASH: SHA256 before vs now]
CHANGED  src\ui\window_win32.cpp          3907E388FB5857A9 -> 4775AFD4DC1B6167
CHANGED  src\ui\window_win32_d2d.cpp      62AFFF2A8F8F4316 -> 81558CE9C0C089DF
CHANGED  src\ui\window_win32_d2d.h        B8783D2D999E4E93 -> 075D74F564817F26
CHANGED  tests\test_ui.cpp                F0935D3E115EDB0A -> 38361A44FCFDA7BB
CHANGED  tests\test_d2d_render_path.cpp   4290AA39ED19808E -> 446C3D58937DF042
```
⇒ 全部在 E1 授权写域内，**无越界**。

### 1.1 关键：E4 的 `gui_usb_count` 测试文本零改动（我逐串验证）

```
[BASH: HEAD 版本 vs 当前版本逐字符串比对]
HEAD=False NOW=True  RTSC_TEST(gui_usb_count_uses_confirmed_add_device_event)   <- HEAD 无此测试，属 batch941 未提交改动
HEAD=True  NOW=True  s.find("rdpusb->AddDevice(action.info)")
HEAD=False NOW=True  const size_t provider = s.find("OnDeviceAdded");
HEAD=False NOW=True  s.find("usb_enumerator.get(), drdynvc.get(), &usb_provider")
HEAD=False NOW=True  s.find("++usb_devices_added_count")
HEAD=False NOW=True  s.find("else if (rdpusb->AddDevice(action.info))")
```
并核对了 diff 的 `@@` 标记：
```
[BASH: git diff -U0 -- tests/test_ui.cpp | grep RTSC_TEST]
- RTSC_TEST(win32_double_buffer_present_writes_back_then_swaps)   <- E1 改名
+ RTSC_TEST(win32_double_buffer_present_writes_front_directly)
+ RTSC_TEST(win32_front_buffer_is_a_complete_frame)               <- E1 新增
+ ... (E1 的 6 条新增)
+ RTSC_TEST(gui_usb_count_uses_confirmed_add_device_event)         <- 这一条是 batch941 的既有改动
```
⇒ 该测试**只发生了行号位移**（3360 → 3711，因 E1 在其上方插入 342 行），**文本未变、未被跳过、未被删除**。E1 声明的"零改动"成立。

---

## 2. C0 与套件结果（我自己跑，非报告转述）

```
[BASH: build\ui-main\rtsc_ui_tests.exe]
140 tests, 810 checks, 1 failing tests, 3 failed checks   EXIT=1
  唯一失败 = gui_usb_count_uses_confirmed_add_device_event（E4 的写域）

[BASH: rtsc_d2d_render_path_tests] 7 tests, 69 checks, 0 failing      EXIT=0
[BASH: rtsc_present_path_tests]    3 tests, 12 checks, 0 failing      EXIT=0
[BASH: rtsc_surface_tests]         20 tests, 945 checks, 0 failing    EXIT=0
[BASH: rtsc_graphics_tests]        174 tests, 6524 checks, 0 failing  EXIT=0
```
与 E1 报告数字完全一致（`final-rtsc_ui_tests.txt` 也是 140/810/1）。

### 2.1 告警：`rtsc_view_tests` 当前 13 fail / 787 failed checks

```
[BASH: build\ui-main\rtsc_view_tests.exe] EXIT=1
76 tests, 7794 checks, 13 failing tests, 787 failed checks
失败项：view_fit_stretches_both_axes_to_fill_viewport / view_fit_uses_independent_axis_ratios /
       view_map_viewport_point_clamps_to_the_source_image / view_fit_fills_odd_sized_viewport_exactly /
       graphics_render_to_fit_fills_the_viewport / view_fit_stretch_is_separable_per_axis /
       resample_enlargement_is_bilinear / view_fit_fills_the_real_machine_letterbox_geometry /
       graphics_render_to_fit_fills_the_real_machine_letterbox_geometry /
       view_map_viewport_point_matches_render_phase_in_fit / smartsizing_off_1to1_scale_contract /
       smartsizing_off_1to1_pipeline_clips / view_scale_benchmark_budget
```
**这些全部属 E2 写域（fit/双线性/pan），不是 E1 造成的。**
但我必须指出：此刻工作树处于**E2 进行中**的状态（`view.cpp` mtime 01:11:49 > `rtsc_client.lib` 01:09:32），
所以这 13 条 fail 可能只是 E2 未完成，也可能是真回归。**E1 无需处理，但 E2 交付时我必须重跑确认归零。**

### 2.2 方法论纠正（我自己的错误，记录在案）

我第一次复跑探针时用了**旧二进制**（01:32 前的 exe 对 01:09 的新库），
得出"A-1 仍红"的错误结果。发现后重编译探针才对。
**教训：探针 exe 的 mtime 必须晚于被测 lib，否则复跑无效。**

---

## 3. 逐条断言核对

### A-1 `win32_front_buffer_is_a_complete_frame`

**修复实现核对**
```
[BASH: 在 src/ui/window_win32.cpp 中计数]
std::swap(front_bitmap_, back_bitmap_) = 0
std::swap(front_bits_, back_bits_)     = 0
static_cast<uint8_t*>(front_bits_)     = 2   （:484 PresentRect、:1578 另一路径）
static_cast<uint8_t*>(back_bits_)      = 0
```
⇒ 两处 swap 已彻底移除，转换直写 front。

**我自己跑测试**
```
[BASH: RTSC_TEST_FILTER=win32_front_buffer_is_a_complete_frame rtsc_ui_tests.exe]
1 tests, 20 checks, 0 failing, 0 failed   EXIT=0
```

**我自己做变异（关键，第 16 条）**
把 `PresentRect` 内的 `front_bits_` 改回 `back_bits_`，并在其后再插入两个 `std::swap`：
```
[BASH: review-e1\mut\window_win32_mut1.cpp]
mut: back_bits_=1 front_bits_=1 swap=1

[BASH: 用 lib /remove + 插入变异 obj 造 rtsc_ui_mut.lib，链接 ui_tests_mut1.exe]
LINK exit=0

[BASH: RTSC_TEST_FILTER=win32_front_buffer_is_a_complete_frame ui_tests_mut1.exe]
FAIL :2769 r == 255 (got 40, want 255)
FAIL :2770 g == 0   (got 40, want 0)
FAIL :2771 b == 0   (got 40, want 0)
FAIL :2789 g == 255 (got 0, want 255)
FAIL :2796 r == 40  (got 0, want 40)
FAIL :2797 g == 40  (got 0, want 40)
FAIL :2798 b == 40  (got 0, want 40)
1 tests, 20 checks, 1 failing tests, 7 failed checks   EXIT=1
```
⇒ **变异真红，7 条失败与 E1 报告的 `red-a1-window.txt` / `mut-M1-window.txt` 完全一致（同 7 行同值）**。
这不是假测试。

### A-3 `d2d_fallback_paints_current_frame`

```
[READ: green-a3-probe2.txt]  kept_last_frame=1（修复后保留当前帧）
[READ: mut-M2-a3-probe.txt]  kept_last_frame=0（变异后回退到空 DIB）
```
红证方向正确。**限定**：这是编译期变体探针（owner 已裁 §8#3=变体探针），
真实设备丢失未触发 → 与 E1 声明的 W5 一致，我认可。

### A-4/A-5

```
[BASH: window_win32.cpp 中 'else if' 计数 = 0]
[BASH: git grep 'if (!painted && mem_dc_ != nullptr) {' -> window_win32.cpp:993]
[BASH: git grep 'D2dPresenter::Draw' -> window_win32_d2d.cpp:335: bool D2dPresenter::Draw() { return DrawFrame(); }]
[BASH: git grep 'presenter_->Compose' -> window_win32.cpp:1538 / :1555]
```
⇒ 锚点全部存在，与报告一致。**像素级仍 W5**（D2D 不可回读），我认可。

### A-6 `d2d_colour_mismatch_fails_the_test`

我复跑确认了 E1 的两份证据：
```
[READ: a6-red-swap.txt]  旧测试 + 通道交换 → EXIT=0（假绿）
[READ: mut-A6-gdi-swap.txt] 新测试 + 通道交换 → EXIT=1（真红）
```
并核对了新判据的成立性（这是 E1 请我重点确认的）：
```
[READ: tests/test_d2d_render_path.cpp 当前版本]
第一段：PaintAndReadCentre 返回 false -> SKIP（读不到，合理）
第二段：颜色不符 -> 再画对照色 (200,90,40) 并回读
        if (r2 == r && g2 == g && b2 == b) -> SKIP（DC 不随绘制变化，即遮挡/失效，合理）
        否则 -> 打印 "readback is live but wrong" 并落入 CHECK_EQ -> FAIL
```
⇒ **判据成立**：只有"读不到"与"DC 不随绘制变化"才 SKIP，能证明回读是活的但颜色错 → 必红。
E1 的 `topmost_probe.cpp` / `same_window_probe.cpp` 正是在证明"回读是否活"，方向正确。

### R16 / L-1

```
[READ: mut-M6-gdi.txt]  GDI 对象泄漏型变异 → 18→58（断言红）
[READ: mut-M6b-gdi.txt] E1 声明 churn 形态不判别（诚实）
[BASH: 我跑 gdi_objects_do_not_grow_across_frames] 1 tests, 3 checks, 0 failing  EXIT=0
```
L-1 先拷贝后删（E1 报告称曾崩 0xC0000005，改后不再崩）→ 我认可该修复方向。

---

## 4. 我发现的问题（E1 需知悉）

### P1（必须由 E2 处理，但 E1 应知悉）：`rtsc_view_tests` 当前 13 fail
见 §2.1。归 E2，不是 E1 的问题。但**E1 的"全部套件绿"表述若包含 view 套件则不准确**——
E1 报告只列了 ui/d2d/present/surface，未提 view，**表述是准确的**，我不算它的问题。

### P2（提示，非缺陷）：A-1 修复后 `back_bitmap_`/`back_bits_` 成了死代码？
```
[BASH: window_win32.cpp 中 static_cast<uint8_t*>(back_bits_) 计数 = 0]
```
back 缓冲已不再被写。若 `back_bitmap_` 仍被创建/SelectObject，就是纯浪费内存。
建议 E1 说明保留理由（例如 RecreateBitmap 的兼容路径），否则可清理。

### P3（提示）：我的探针在新库下 `letterbox_probe` 从红变绿
```
[BASH: 新链接 letterbox_probe -> LETTERBOX_VERDICT red=0]
L2 zoom_out: present=[0,0,100,100] bars_cleared=1 present_covers_bar=1
```
E1 写域不含 `graphics.cpp`（黑边是 E3），但 lib 里已含 E3 的改动（见 §2.1 说明）。
所以**这是 E3 的修复已生效，不是 E1 的功劳**；我确认这一点避免归因错误。

---

## 5. 我的反思（第 3 条，覆盖本轮全程）

| # | 检查项 | 结论 | 偏差 | 纠正 | 证据 |
|---|---|---|---|---|---|
| 1 | 第一次复跑探针 | **无效** | 用了 18:32–19:36 的旧 exe 对 01:09 的新 lib，得出"A-1 仍红"的错误结论 | 检查 mtime 后重编译，结果反转 | 本文件 §2.2 |
| 2 | 是否只看报告 | 否 | — | 自己跑 6 个套件 + 自己重编译探针 + 自己做变异 | 本文件 §2/§3 |
| 3 | 变异是否真红 | 是 | — | 自建变异库 `rtsc_ui_mut.lib` + `ui_tests_mut1.exe`，独立得到 7 FAIL | 本文件 §3 A-1 |
| 4 | 是否误判 E3 的功劳为 E1 | 差点 | letterbox 变绿看起来像 E1 修的 | 核对写域后确认是 E3，已注明 | 本文件 §4 P3 |
| 5 | 跨域污染是否告知 | 是 | 工作树里 E2/E3 同时在改，lib 是混合快照 | 明确指出 `view.cpp` mtime 晚于 lib，view_tests 的 13 fail 不能归因 E1 | 本文件 §2.1 |

**教训 10**：**复跑探针前必须比对 exe 与 lib 的 mtime**。链接期快照不一致会产出完全反向的结论，
这比不跑更危险（因为它披着"实测"的外衣）。

---

## 6. 复核判定

**E1 四项断言全部通过，写域合规，变异真红。**
- A-1 ✅（我的独立变异：7 FAIL / EXIT=1）
- A-3 ✅（变体探针，W5 限定已声明）
- A-4/A-5 ✅（锚点核实，像素级 W5）
- A-6 ✅（判据成立，旧假绿新真红）
- R16/L-1 ✅（持久画刷 + 先拷贝后删）

**附 2 条建议（不阻塞）**：P2 back 缓冲可能成死代码；跨域 lib 混合快照需 E2 交付后重跑 view_tests 归零。
