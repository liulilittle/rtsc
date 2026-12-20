# Batch1049 审计 A（自顶向下）— 双审收敛版

## 收敛结论
唯一确证缺陷 D1。D2 降级、D3 更正（见文末协商），双方盖章：AI-A + AI-B 一致。

## ①查问题 / 红色探针实证
缺陷断言先探针红。temp 探针 `C:\Users\liulilte\AppData\Local\Temp\opencode\batch1049_tick_glyph_probe.ps1`
`[BASH:powershell -File batch1049_tick_glyph_probe.ps1]` 输出：
```
[PROBE] U+2713 (current kMenuTick) missing from DEFAULT_GUI_FONT = True
[PROBE] U+221A (candidate replacement) present = True
[RED] kMenuTick U+2713 renders as tofu box -> menu ticks invisible -> user perceives 'did nothing'. DEFECT CONFIRMED.
EXITCODE=1
```
双探针已核验：U+2713/2714 MISSING，U+221A/25CF/00D7 PRESENT。非仅代码索引，含运行时 GDI 度量。

## ②根因 / ROOTCAUSE
`kMenuTick = L"\u2713"`(window_win32.cpp:1557) 由 `MenuFont()=GetStockObject(DEFAULT_GUI_FONT)`(:1656-1657) 绘制勾选(:1721)。该字体缺 U+2713 字形，GDI 画成空白方框（batch1002/975 同类教训）。全屏/智能调整/智能卡/当前缩放预设的 owner-draw 勾选态全不可见——功能实际生效，但用户看不到反馈，主观判定“点了没反应”。根因是字形与字体不匹配，非 handler/路由缺陷。

## ③方案 / plan
将 kMenuTick 换为该字体实际存在的字形（U+221A 或 U+00D7，探针已证 PRESENT）；保留 owner-draw 勾选机制。回归断言用 WM_DRAWITEM 像素探针（非源码串），变异为 U+2713 时转红、U+221A 时转绿。

## ④协商盖章
- D2（保存项系统模态）降级：GetSaveFileNameW 自带模态是常规行为，gate(:4289/:4324) 已修 debug 卡死，非缺陷。AI-A 采信 AI-B。
- D3 更正：22/22 WM_COMMAND→PollEvent 链路已验证（AI-B），缺口不在路由而在可见反馈层，即 D1。AI-A 采信。
- 双方盖章一致：单一确证缺陷 D1。报告 ≤600 字。

逐项映射：11 类+13 预设 ID/handler 一一对应(:1795-1839)，无漏映射；可见反馈仅 D1 受损。
