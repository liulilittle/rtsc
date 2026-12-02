# batch942 E1（窗口层）执行报告

范围：`src/ui/window_win32.cpp`、`src/ui/window_win32_d2d.cpp`、`src/ui/window_win32_d2d.h`、
`tests/test_ui.cpp`（仅双缓冲/连接栏画刷相关，未触碰 `gui_usb_count_uses_confirmed_add_device_event`）、
`tests/test_d2d_render_path.cpp`。备份：`.opencode/backups/batch942-exec-e1/`（改动前五文件）。

## 0. 最终状态

> P1 补充（审计 AI-1 复核提出）：`back_bits_`/`back_bitmap_` 在 A-1 后已无任何读取者，
> 属纯死内存（每窗口多一整块满屏 DIB）。已按 P1 清理：单 DIB `RecreateBitmap`，守卫测试改写为
> `win32_double_buffer_recreate_carries_the_frame`（断言 back 缓冲不存在 + 顺序 create→copy→delete）。
> 红证 red-P1.txt（3 FAIL），绿 P1FINAL-rtsc_ui_tests.txt，P1 后 A-1 真实窗口变异仍 7 FAIL
> （mut-P1-a1.txt），A-3 行为探针仍 kept_last_frame=1（P1-a3-probe.txt）。

| 目标 | 结果 |
|---|---|
| C0 构建（vcvars64 + `build/ui-main`，`rtsc_ui_tests` `rtsc_d2d_render_path_tests` `rtsc_present_path_tests`） | EXIT=0，0 error 0 warning（`/W4 /WX`） |
| `rtsc_ui_tests` | **140 tests / 812 checks / 1 failing（3 failed checks）** —— 唯一失败是 E4 归属的 `gui_usb_count_uses_confirmed_add_device_event`（未改动该测试） |
| `rtsc_d2d_render_path_tests` | **7 tests / 69 checks / 0 failing**（其中 A-6 的 D2D 半段运行期 SKIP，见 §W5） |
| 影响范围附加 | `rtsc_present_path_tests` 0 failing（该文件另有并发代理新增 2 例，非 E1 改动）；`rtsc_surface_tests` 20/945/0 |

## 1. 逐项：红 → 绿 → 变异

### A-1 撕裂（front 不完整）

实现：`PresentRect` 把脏行直接 `RgbaToBgra(... front_bits_ ...)`；删除
`std::swap(front_bitmap_, back_bitmap_)` 与 `std::swap(front_bits_, back_bits_)`（源码中两处 swap 已不存在）。
`RecreateBitmap` 只维护一块 DIB：resize 时 create→copy→delete（先拷贝旧帧，后去选删除）。

- 红 1（结构测试，修复前）：`win32_double_buffer_present_writes_front_directly`
  `FAIL test_ui.cpp:2603 dst != std::string::npos`（旧码只写 back_bits_）。
  evidence/batch942-exec-e1/red-ui-before.txt
- 红 2（真实窗口，修复前）：`win32_front_buffer_is_a_complete_frame`
  7 个 FAIL：`r==255 got 40`（P3 形态：重绘旧矩形回退成背景）、`g==255 got 0`、`r==40 got 0`。
  evidence/batch942-exec-e1/red-a1-window.txt
- 绿：两测试均 OK（final-rtsc_ui_tests.txt）。
- 变异 M1（把目标改回 back_bits_ 并恢复两次 swap）：结构测试 FAIL（mut-M1-struct.txt）；
  真实窗口测试 7 个 FAIL（mut-M1-window.txt）→ 判别力成立。

### A-3 D2D 失败回退（DIB 从未维护 → 黑屏）

实现：`presenter_->Present()` 返回 false → `presenter_.reset()` 后**同一次调用**
`ConvertWholeSurfaceToDib()`（整屏 1280×1024 级 RgbaToBgra 直写 front DIB）+ 整屏 `InvalidateRect`。

- 红（修复前行为，审计变体探针）：`kept_last_frame=0`（evidence/batch942-audit-a/d2d-fallback-red.txt）。
- 红（结构测试，修复前）：`win32_d2d_failure_repaints_the_whole_dib` 5 个 FAIL（red-ui-before.txt）。
- 绿（结构）：final-rtsc_ui_tests.txt OK。
- 绿（行为，变体探针 `RTSC_TEST_D2D_FAIL_AFTER=2`，产品代码 + 注入失败的 d2d 副本）：
  `P14 far_from_patch=255,0,0 patch=0,255,0` / `kept_last_frame=1` / EXIT=0
  （green-a3-probe2.txt）。
- 变异 M2（删掉整屏重转）：结构测试 4 FAIL（mut-M2b.txt）；行为探针
  `far_from_patch=0,0,0` / `kept_last_frame=0` / EXIT=1（mut-M2-a3-probe.txt）。

### A-4 WM_PAINT 中 Repaint 失败后同帧 GDI 重绘

实现：去掉 `else if (mem_dc_ != nullptr)`；改为
`painted = presenter_->Repaint()`；`if (!painted && mem_dc_) { if (!dib_is_current_) ConvertWholeSurfaceToDib(); BitBlt(...) }`。

- 红（修复前）：`win32_paint_falls_back_to_gdi_in_the_same_message` FAIL（red-ui-before.txt 中 else-if 守卫）。
- 绿：OK。
- 变异 M4（恢复 else-if + 死守卫）：FAIL（mut-M4.txt），且测试同时要求
  `if (!painted && mem_dc_ != nullptr) {` 原样存在，防止"painted 恒真"式假绿。

### A-5 D2D Compose 后未 Draw（overlay 晚一帧）

实现：`D2dPresenter::Draw()`（新公开方法，转 `DrawFrame()`）；`PaintConnectionBarToDib()`
在 `Compose(条带)` 成功后**同一 WM_PAINT 内** `presenter_->Draw()`；隐藏遮罩分支同样
`Compose(nullptr,...)` 后 `Draw()`。

- 红（修复前）：`win32_d2d_paint_composes_bar_in_the_same_frame` FAIL `draw != npos`（red-ui-before.txt）。
- 绿：OK。
- 变异 M5（删掉 Compose 后的 Draw）：**首版仍绿 → 假测试**，原因是函数前部隐藏分支里的
  `presenter_->Draw()` 也被 find 到。已把断言收紧为"在 `Compose(bar_bits_)` 之后的
  `bar_overlay_visible_ = true;` 之后再找 Draw"；再变异即 FAIL（mut-M5b.txt）。

### A-6 颜色不符必须 FAIL（原 SKIP/NOTE 吞错）

实现：`ProbeReadback` 用**同一窗口**两次不同颜色绘制；仅当
(a) 完全读不到像素或 (b) 两次读数完全相同（DC 不随绘制变化：遮挡/最小化/看不到 swap chain）
才 SKIP；有变化但颜色不对 → `CHECK_EQ` FAIL。GDI 与 D2D 两半都按此判定（原实现 D2D 只 NOTE）。

- 红（假绿对照）：修复前测试在通道交换缺陷下 EXIT=0（审计 a6-red-swap.txt，7 tests/66 checks/0 fail）；
  现在同一通道交换变异 → FAIL，EXIT=1（mut-A6-gdi-swap.txt：
  `GDI readback is live but wrong: expected (10,20,30), got (30,20,10)`）。
  **这是本轮 A-6 的关键红证：同一缺陷，旧测试绿、新测试红。**
- 绿：final-rtsc_d2d_render_path_tests.txt（0 fail；D2D 半段运行期 SKIP，见 W5）。
- 变异：同上通道交换（GDI 半段判 FAIL）。
- 修复过程中的一个真实缺陷：首版用"两个新窗口各画一色"比较，窗口按 CW_USEDEFAULT 级联到不同屏幕位置，
  D2D 半段误判为 FAIL（got 131,108,94）。已用探针（same_window_probe / topmost_probe）定位为
  测试缺陷而非产品缺陷，改成同一窗口内两次绘制。

### R16 连接栏画刷持久化

实现：`bar_background_`（0x1E1F24）、`bar_button_fill_`（0x2A2A2A）在 `Start()` 创建，
`Destroy()` 删除；`PaintConnectionBar` 与 `PaintConnectionBarToDib` 不再 Create/Delete。

- 红（修复前）：`win32_bar_brushes_are_persistent` 7 个 FAIL（red-ui-before.txt）。
- 绿：OK。
- 变异 M6（PaintConnectionBar 改回每帧 Create+Delete）：结构测试 2 FAIL（mut-M6.txt）。
- `gdi_objects_do_not_grow_across_frames`：**诚实说明**——"每帧成对 Create+Delete"这种 churn
  在本机进程 GDI 计数上前后一样（17→17、21→21），因此该测试对 churn 形态**不判别**；
  它的判别力由**泄漏型**变异证明：去掉 `DeleteObject(background)` 后 `before=18 after=58` FAIL
  （mut-M6b-gdi.txt）。旧实现是 churn 而非泄漏，所以该断言在旧码上也是绿——这不是假测试
  （泄漏红证在手），但它不是 A-1 那种"旧码必红"的断言，已在 W5 声明其判别边界。

### L-1 显式去选后再删位图

实现：`mem_dc_stock_` / `bar_dc_stock_` 保存首次 `SelectObject` 返回的原 stock 位图；
`RecreateBitmap` / `CreateConnectionBarDib` 在删除旧位图前 `SelectObject(dc, <stock>)`，
`SelectObject(dc, nullptr)` 已从源码移除。**顺序**：先把旧帧读取/复制到新缓冲，再去选、删除
（第一版先删后复制 → 立即释放 bits → `window_win32_backend_creates_a_window` 崩溃
0xC0000005，已按根因把 copy 提到 delete 之前）。

- 红（修复前）：`win32_dib_rebuild_deselects_before_delete` FAIL（red-ui-before.txt）。
- 绿：OK；且 `window_win32_backend_creates_a_window` 等真实窗口测试全部恢复。
- 变异 M7（恢复 `SelectObject(mem_dc_, nullptr)`）：FAIL（mut-M7.txt）。

## 2. 未验证项（W5）

1. **A-6 D2D 半段**：本机真实窗口 DC 对 D2D 的 DXGI swap chain 恒定读到窗口后方像素
   （topmost_probe：topmost=1 时两次不同填充都读 255,255,255；topmost=0 时恒定 109,87,74），
   因此 D2D 半段按设计 SKIP（"DC 不随绘制变化"）。颜色顺序由结构断言
   （kSurfaceFormat=R8G8B8A8、overlay=B8G8R8A8、CopyFromMemory 上传）与 GDI 半段的实像素断言共同保证。
2. **A-5 像素级**：DXGI swap chain 不可回读（同上），A-5 只有结构断言 + 审计顺序证据。
3. **A-3 真实设备丢失**：行为证据来自"注入 Present 返回 false"的变体探针（契约 §A 裁决路线），
   真实 D2D 设备丢失路径未触发。
4. **R16 计数断言的边界**：见 §1 R16 的诚实说明（churn 形态不增长，泄漏形态才增长）。
5. A-1 的真实窗口断言依赖交互桌面（当前为 console 会话，GetPixel 可用）；锁屏/无桌面时按 SKIP 可见输出。

## 3. 纪律记录

- 全量构建 `cmake --build build/ui-main` 当前失败于 `tests/test_rdpusb.cpp`（`pending_channels`
  成员不存在），该文件与 `include/rtsc/channel/rdpusb_client.h` 在本次开工前即为他人未提交改动
  （`git status` 初始快照已列 M），不在 E1 写域，未触碰。E1 自己的两个目标及其依赖链构建零错误零警告。
- 未执行任何回退类 git 操作；变异通过备份副本 + 写回 + 恢复完成，恢复后强制刷新 mtime 重编
  （曾因 mtime 早于 obj 导致一次“静态链接旧对象”的假绿，已纠正并复测）。
- E4 归属的 `gui_usb_count_uses_confirmed_add_device_event` 经字符串比对确认**零改动**
  （E1 改动前后该测试函数体逐字节相同）。
- 写域核对：`git status` 中 E1 只改 5 个允许文件；`tools/**`、`docs/**`、`src/client/**`、
  `include/rtsc/client/**` 均未触碰（`src/client/*` 现有 M 状态为他人改动，开工前即存在）。
- `tests/test_ui.cpp` 中另有他人新增的 batch941-B 测试（`gui_reconnect_rebinds_all_static_channel_handlers`
  等），非 E1 改动；`git diff` 只用于只读核对。

## 4. 反思

**不足 1：误信"同屏幕两次采样"能用来判颜色。** 首版 A-6 用两个新窗口（CW_USEDEFAULT 级联位置）
各画一色比较，D2D 半段读出 (131,108,94) 误判为缺陷；topmost/same_window 探针证明是采样点不同。
纠正：改成同一窗口内两次绘制；并把"DC 不随绘制变化"确立为 SKIP 的唯一条件。
教训：**跨窗口/跨屏幕位置的像素比较不是判据**，必须先证"读数跟随绘制变化"再用它判颜色。

**不足 2：A-5 测试首版是假绿。** 断言 `find("presenter_->Draw()", compose)` 命中了函数前部
隐藏遮罩分支的同名调用，删掉 Compose 后的 Draw 仍然绿。纠正：以 `Compose(bar_bits_)` 之后、
`bar_overlay_visible_ = true;` 之后的位置为起点再断言。教训：**源码守卫必须锚定在缺陷所在路径
唯一的语句之后**，否则同名调用会替它通过。

**不足 3：L-1 首版先删后拷贝，直接崩溃。** `SelectObject(stock)` + `DeleteObject` 会立即释放
DIB bits，而 RecreateBitmap 随后才 memcpy 旧 front_bits_ → 0xC0000005（真实窗口测试暴露）。
纠正：把旧帧读取/复制整体提前到去选/删除之前。教训：**"显式去选"改变了位图生命周期，
所有依赖"延迟删除还能读"的旧代码必须同批审计**（这正是 L-1 的隐患本体）。

**不足 4：一次 mtime 假绿。** 备份恢复后文件 mtime 早于 .obj，ninja 判定无需重编，跑出旧对象的
"全绿"假象（伴随残留 MUT 代码）。纠正：恢复后强制刷新 mtime 并确认编译行出现；此后每次变异都确认
构建输出包含目标 obj。教训：**变异-恢复循环必须验证"编译真的发生"**，否则红/绿证据都不可信。

**不足 5：R16 计数断言的判别边界一开始没说清。** churn 形态（成对 Create/Delete）在
GetGuiResources 的前后采样上看不出增长；只有泄漏形态会红。已改为在报告与 W5 中显式声明
"该断言判泄漏，不判 churn"，并用泄漏变异取得红证，避免把"旧码也绿"误读成假测试。

**流程偏差**：全量构建被他人未提交的 `test_rdpusb.cpp` 阻断；未擅自修他人文件，改为只构建 E1 目标
及其依赖（`rtsc_ui_tests`/`rtsc_d2d_render_path_tests`/`rtsc_present_path_tests`/`rtsc_surface_tests`）
并报告阻断原因。

**不足 6（复核后补）：A-1 修复后遗留了一整块死 DIB。** 我只验证了"swap 消失、front 直写"，
没有追问 `back_bitmap_`/`back_bits_` 在删除 swap 之后是否还有读者——实际为零，于是每窗口白占
一整块满屏内存（1280×1024 约 5 MB）。审计 P1 指出后才清理，并新增守卫
`win32_double_buffer_recreate_carries_the_frame` 把"不存在 back 缓冲"钉住。
教训：**删除一个机制后必须清点它依附的全部数据结构**（swap 删了，back 缓冲就成了死代码），
"测试变绿"不等于"改动无残留"。

**不足 7：并发代理改动会混入影响范围计数。** P1 复测时 `rtsc_present_path_tests` 从 3/12 变为
5/22，一度让我怀疑自己越界；核对 `git status`/diff 后确认是该文件另有并发改动（E1 从未编辑它），
报告中已如实标注。教训：**共享工作树的影响范围计数必须注明来源归属**，不能把并发改动算作自己的结果。
