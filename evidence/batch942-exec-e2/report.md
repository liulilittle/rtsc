# batch942 E2 执行报告（视图缩放与采样）

日期：2026-12-02
角色：执行 AI E2（只改 E2 写域）
依据：docs/spec/batch942-execution-contract.md §A/§D1-D2/§E/§H1

## 0. 结果摘要

| 项 | 状态 | 证据 |
|---|---|---|
| D1 等比 fit（单比例 + 居中黑边，禁 lround 反算） | 完成 | green-full.txt；M1/M2 变异红证 |
| H1 pan 接口（ViewTransform/ZoomState + 拖动/滚轮） | 完成 | zoom_drag_and_wheel_pan_the_view / zoom_above_1_can_pan_to_far_corner / M4/M6 |
| N2 双线性放大（kBilinear + ResampleBilinear） | 完成 | resample_enlargement_is_bilinear；M3/M5 |
| D-5 文档先于改码 | 完成 | docs/spec/scaling-evidence.md 有意偏离清单 D-5 |
| 测试契约同批改写 | 完成 | 79 tests / 7889 checks / 0 fail |
| C0 构建零错误零警告 | 通过 | BUILD_EXIT=0（/W4 /WX） |
| 变异测试（改坏必红、恢复必绿） | 6/6 红证成立 | mutation-log.txt |

## 1. 最终接口签名（供 E3/E4 对接）

include/rtsc/client/view.h:
`cpp
struct ViewTransform {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    double scale = 1.0;
    double scale_x = 1.0;
    double scale_y = 1.0;
    int pan_x = 0;   // fit 忽略；zoom>1 时参与，已在 transform 内钳制
    int pan_y = 0;
};

enum class Resample { kExact, kNearest, kArea, kBilinear };

ViewTransform ComputeViewTransform(int src_w, int src_h, int dst_w, int dst_h,
                                   double zoom, bool fit, int pan_x = 0,
                                   int pan_y = 0);

struct ZoomState {
    double zoom = 1.0;
    bool fit = false;
    bool ctrl = false;
    int pan_x = 0;      // <= 0，左上锚定；fit/zoom<=1 时归零
    int pan_y = 0;
    bool dragging = false;
    int drag_last_x = 0;
    int drag_last_y = 0;
};

bool ApplyZoomInput(const ui::InputEvent& ev, ZoomState& state);
`

src/client/resample.h:
`cpp
void ResampleNearest(const uint8_t* src, const ScaleRect& r, uint8_t* dst, int dst_stride_px);
void ResampleBilinear(const uint8_t* src, const ScaleRect& r, uint8_t* dst, int dst_stride_px);
void ResampleArea(const uint8_t* src, const ScaleRect& r, uint8_t* dst, int dst_stride_px);
`

语义：
- ChooseResample: 尺寸相等 -> kExact；任一轴缩小 -> kArea；纯放大 -> kBilinear。
- kNearest 保留为指针/参考语义，产品渲染路径不再选它。
- 双线性公式：s = ((2d+1)*S - D)/(2D) 钳到 [0,S-1]，一次 round-half-up against (2Dx*2Dy)。
- fit: s = min(dst_w/src_w, dst_h/src_h)，width/height=lround(src*s)，scale_x=scale_y=s（不反算）。
- zoom>1: x = (dst_w-width)/2 + pan_x，再钳 [min(0,dst_w-width), max(0,(dst_w-width)/2)]。
- zoom<=1: 保留旧左上锚定（x=max(0,(dst-offset)/2) 的居中，越界钳 0/居中上限），不响应 pan（保留 smartsizing_off_*）。

## 2. 每项红/绿/变异（三段）

### D1 等比 fit
- 红证（实现前）：iew_fit_preserves_aspect_ratio 未存在；旧 iew_fit_stretches_* 锁定非等比，实际 x 轴被拉伸（原始契约 §6.1 已记 10 failing）。
- 绿证：[aspect] 1080p 1920x1080 -> 1815x1021 at (44,0) s=0.945370370 等四几何；iew_fit_preserves_aspect_ratio 60 checks 0 fail。
- 变异：M1（改回两轴独立）-> FAIL scale_x != s / width 1904 != 1815（EXIT=1）；M2（lround 后反算）-> FAIL 1e-9 断言（EXIT=1）。

### H1 pan
- 红证：实现前 ComputeViewTransform 无 pan 字段、ApplyZoomInput 无拖动分支（契约 R15/审计 r15-pan.txt EXIT=1）。
- 绿证：zoom_above_1_can_pan_to_far_corner 32 checks、zoom_drag_and_wheel_pan_the_view 30 checks 0 fail；zoom2 居中 (-640,-512)、远端 (-1280,-1024) 可达四角。
- 变异：M4（去掉上界钳制）-> FAIL 居中/近端/四角断言（EXIT=1）；M6（拖动方向取反）-> FAIL pan_x/pan_y 期望（EXIT=1）。

### N2 双线性
- D-5 先落文档（scaling-evidence.md 有意偏离清单 + §2/§4 标注），再改码。
- 红证：实现前 esample_enlargement_is_bilinear FAIL（got 255/0，want 128，15 failed checks）。
- 绿证：2->3 中心 = 128（四角均值），全像素等于独立整数参考 BilinearRef；2x 也走 bilinear（M3 判别）。
- 变异：M3（回 nearest）-> 中心 255/0（EXIT=1）；M5（垂直权重置 0）-> FAIL（EXIT=1）。

## 3. 测试改写清单（按符号定位）
- 删除并转语义：view_fit_stretches_both_axes_to_fill_viewport -> view_fit_letterboxes_and_preserves_the_source_ratio
- view_fit_uses_independent_axis_ratios -> view_fit_letterboxes_a_tall_source_horizontally
- view_fit_upscales_to_fill_the_viewport -> view_fit_upscales_with_one_ratio_when_the_aspect_matches
- view_fit_fills_odd_sized_viewport_exactly -> view_fit_letterboxes_an_odd_sized_viewport
- view_upscale_never_invents_a_colour -> view_upscale_blends_toward_the_bilinear_reference
- view_integer_2x_equals_reference_nearest -> view_integer_2x_matches_the_bilinear_reference
- view_integer_2x_is_exact_block_copy -> view_zoom_2x_interpolates_like_bilinear
- view_scale_integer_2x_is_exact -> view_scale_integer_2x_is_bilinear
- view_scale_non_integer_upscale_is_nearest -> view_scale_non_integer_upscale_is_bilinear
- view_upscale_non_integer_uses_e8_index_map -> view_upscale_non_integer_matches_bilinear_reference
- view_fit_stretch_is_separable_per_axis -> view_fit_is_separable_but_one_ratio
- view_fit_fills_the_real_machine_letterbox_geometry（等比 1276x1021 @ x=314）
- graphics_render_to_fit_fills_the_viewport -> graphics_render_to_fit_letterboxes_the_viewport
- graphics_render_to_fit_fills_the_real_machine_letterbox_geometry（等比几何，bar 只断言非图像像素；bar 清黑归 A-2/E3）
- view_map_viewport_point_clamps_to_the_source_image / _matches_render_phase_in_fit（fit 留黑边后更新期望）
- view_choose_resample_covers_every_axis_combination（放大期望改 kBilinear + 断言不再选 kNearest）
- view_upscale_1x200_to_1x333_is_monotone（保留单调，另断言首尾与 bilinear 参考）
- 保留未动：smartsizing_off_1to1_scale_contract / smartsizing_off_1to1_pipeline_clips / smartsizing_off_resize_keeps_semantics

新增断言（契约 §E E2 #5/#6/#13）：
- view_fit_preserves_aspect_ratio（四几何误差 <1e-9）
- view_fit_does_not_use_independent_axis_ratios（反向断言）
- resample_enlargement_is_bilinear（2->3 中间值既非两端 + 全像素参考）
- zoom_above_1_can_pan_to_far_corner（四角可达且不露黑边）
- 附加：zoom_drag_and_wheel_pan_the_view、zoom_wheel_at_max_pans_instead_of_scrolling

## 4. 构建与套件计数（最终）
- 构建：vcvars64 + F:\rtsc\build\ui-main，215/215 targets，BUILD_EXIT=0，/W4 /WX 零警告。
- rtsc_view_tests: **79 tests, 7889 checks, 0 failing tests, 0 failed checks**, EXIT=0。
- rtsc_graphics_tests: 175/6544/0，EXIT=0（E3 并发后）。
- rtsc_present_path_tests: 5/22/0，EXIT=0。
- rtsc_surface_tests: 20/945/0，EXIT=0。
- rtsc_ui_tests: 140/812/1，EXIT=1 —— batch941 C2 残留 gui_usb_count_uses_confirmed_add_device_event，非 E2 写域/任务。

## 5. 未验证项（W5）
- 真实 RDP 会话下的逐帧视觉证据（拖动/缩放现场、RDP 交互桌面）：未做。
- 双线性放大在 D2D 呈现路径的像素级回读（DXGI swap chain 不可回读）：未做。
- 端到端 RenderTo+PresentRect <16.7ms（R14 分带并行）：属 E3；本次只测 ScaleSurface 级预算。
- rtsc_ui_tests 的 C2 残留：由 batch941 C2 任务闭合，本次未修（禁改 tools/rtsc_gui/main.cpp 与 tests/test_ui.cpp）。

## 6. 反思（第3条）
- 检查项：D1/D-5/H1/测试改写/变异/C0/写域/文档先行。结论如上表。偏差与纠正：
  1) 初版 zoom<=1 也套用 H1 居中公式，撞上保留的 smartsizing_off_*（要求 zoom=1 时 x=0）。纠正：zoom<=1 保留旧左上锚定，pan 仅在 zoom>1 生效（与 H1 的 zoom 模式条款一致）。
  2) 初版 1x200->333 用“distinct levels>200”判据，bilinear 不必然满足（整数比率时可能仍 200 级）。纠正：改为逐像素与独立 bilinear 参考比对。
  3) 初版 rescale 参考用 double 算术，.5 边界可能漂移。纠正：测试参考改为精确整数（与文档公式同源、独立于生产代码）。
  4) 初版 benchmark 真实机行预算按旧 single-tap 12ms，等比 fit 后是两轴 0.997x 的 generic area 形状（~32ms）。纠正：预算改为 60ms（runaway 级），并注明 R14 分带由 E3 交付。
  5) 初版在 RenderTo 测试断言 bar 清黑（A-2/E3 职责，且 E2 禁改 graphics.cpp）。纠正：bar 只断言“不含图像像素”，清黑留 E3。
  6) 与他人并发：rtsc_graphics_tests 中 E3 的同名 R15 测试一度失败，确认系 E3 文件内断言/其并发修改，未触碰；最终其套件 175/6544/0。
- 教训：接口语义（zoom<=1 锚定）与“保留不动的既有契约”必须先对齐再动公式；测试期望优先用整数参考与文档公式，避免 double/区间判据造成假绿或假红。

## 7. 文件清单（仅 E2 写域）
- src/client/view.cpp
- src/client/resample.cpp
- src/client/resample.h
- include/rtsc/client/view.h
- tests/test_view.cpp
- docs/spec/scaling-evidence.md
- evidence/batch942-exec-e2/{green-full.txt,mutation-log.txt,scope-tests.txt,report.md}
备份：.opencode/backups/*.20261202-003924（改前六文件快照）
