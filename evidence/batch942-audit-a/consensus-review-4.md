# CONSENSUS-final.md 终版核对（AI-1，第四轮）— 双审闭环

对象：`F:\rtsc\evidence\batch942-audit-b\CONSENSUS-final.md`（12868 B / 153 UTF-8 行）

## 结论：**双审闭环**

L56-60 与 §6 第 8 条均正确。此外我按新确立的规则（禁止 `Get-Content` 默认解码）
把文档引用的**全部行号**重核了一遍，无一处偏差。

---

## 1. L56-60（行号说明，本轮新增段）核对

```
[READ:CONSENSUS-final.md:57](UTF-8 字节读取)
  不要用行号定位：tests/test_ui.cpp 含 236 个非 ASCII 字符，
  中文 locale 下 PowerShell 5.1 默认按 GBK 解码会吞掉 7 个 LF（导致行号偏低 7），
  权威行号为 2588/2599/2608，且 HEAD 与工作树一致、零位移，
  行号证据只能用 git grep -n 或 UTF-8 字节 LF 计数获取。
```
三项断言我逐条验证：

| 断言 | 我的独立验证 | 结果 |
|---|---|---|
| 236 个非 ASCII 字符 | `[BASH: UTF8 解码后 [\u0080-\uFFFF] 计数] = 236` | ✅ |
| GBK 吞 7 个 LF | `[BASH: utf8LF=3720, gbkLF=3713, delta=7]` | ✅（AI-2 报 3721/3714，差 1 是末行计数口径，delta 一致） |
| 权威行号 2588/2599/2608 | `[BASH: git grep -n HEAD] 2588/2599/2608` + `[BASH: 工作树字节 LF 计数] 2588/2599/2608` | ✅ 且零位移 |

## 2. §6 第 8 条（教训）核对

```
[READ:CONSENSUS-final.md:141-144]
8. 中文 locale 下 PowerShell 5.1 的文本读取不可作行号依据（Get-Content 默认按 GBK(936) 解码，
   文件含非 ASCII 字符时会吞掉 LF；实测 test_ui.cpp：UTF-8 3721 行 vs GBK 3714 行，差 7 行）。
   行号证据必须用 git grep -n / UTF-8 字节 LF 计数获取，或干脆改用符号定位。
   两位审计都踩了这个坑且都误判成"对方前提有误"，往返两轮才收敛，这是本轮最贵的一课。
```
内容准确，且明确记录了"双方都误判"这一事实。我认可。

## 3. 全文行号复核（本轮扩展，防止同类问题潜伏）

**第一步：确认哪些被引文件有 GBK 风险**

```
[BASH: 逐文件 UTF8 vs GBK 的 LF 计数]
main.cpp                  nonASCII=48   utf8LF=5044 gbkLF=5044 delta=0
graphics.cpp              nonASCII=2    utf8LF=2831 gbkLF=2831 delta=0
view.cpp                  nonASCII=8    utf8LF=357  gbkLF=357  delta=0
test_view.cpp             nonASCII=8    utf8LF=2168 gbkLF=2168 delta=0
test_ui.cpp               nonASCII=236  utf8LF=3720 gbkLF=3713 delta=7  <- 唯一有风险者
test_d2d_render_path.cpp  nonASCII=0    utf8LF=335  gbkLF=335  delta=0
graphics.h                nonASCII=0    utf8LF=705  gbkLF=705  delta=0
window_win32.cpp          nonASCII=196  utf8LF=1775 gbkLF=1775 delta=0
```
⇒ 只有 `test_ui.cpp` 有 delta=7；其余文件零风险。

**第二步：文档引用的行号逐条验证内容（UTF-8 字节读取）**

| 文档引用 | 实测内容 | 结果 |
|---|---|---|
| `main.cpp:239` | `"  zoom: 1.0 = 1:1 (the default). fit: 1 = fit to window.\n"` | ✅ |
| `main.cpp:1483` | `const bool missing_credentials = user.empty() || password.empty();` | ✅ |
| `main.cpp:1734` | `if (!save_rdp_path.empty()) {` | ✅ |
| `main.cpp:1611` | `// View options: zoom (1.0 = 1:1) and fit. The default is FIT: the remote` | ✅ |
| `main.cpp:1631` | `bool fit_arg = args.size() >= 10` | ✅ |
| `graphics.cpp:373-377` | `MarkSurfaceRectDirty(pointer_x_, pointer_y_, cw, ch)` / `MarkSurfaceRectDirty(nx, ny, cw, ch)` | ✅ |
| `graphics.cpp:378` | `coarse_dirty = true;` | ✅ |
| `graphics.cpp:547` | `if (coarse_dirty) {` | ✅ |
| `graphics.cpp:2296` | `const auto clear_if_hit = [&](int bx, int by, int bw, int bh) {` | ✅ |
| `graphics.cpp:2367` | `*present_out = Rect{cx0, cy0, cx1, cy1};` | ✅ |
| `graphics.cpp:2744-2745` | `const int px = static_cast<int>(pointer_x_) - origin_x_;` / `py = ... - origin_y_;` | ✅ |
| `view.cpp:70-72` | `if (fit) { scale_x = dst_w/src_w; scale_y = dst_h/src_h;` | ✅ |
| `view.cpp:82-97` | `if (fit) { ... return vt; }`（提前 return） | ✅ |
| `view.cpp:101-108` | `vt.width = lround(...)` ... `vt.scale_y = height/src_h` | ✅ |
| `view.cpp:110-113` | `vt.x = (dst_w - vt.width)/2; ... if (vt.y < 0) vt.y = 0;` | ✅ |
| `view.cpp:242-315` | `ApplyZoomInput(...)` 起止 | ✅ |
| `view.h:23-39` | `struct ViewTransform { x,y,width,height,scale,scale_x,scale_y }`（无偏移字段） | ✅ |
| `graphics.h:129` | `const Rect& dirty_region() const noexcept { return dirty_region_; }` | ✅ |
| `test_d2d_render_path.cpp:312-316` | SKIP 分支（`return;` 在 `:315`） | ✅ |
| `test_d2d_render_path.cpp:326-331` | NOTE 分支（无 CHECK） | ✅ |
| `window_win32.cpp:445-452` | `RgbaToBgra(back_bits_ + offset ...)` 脏行转换 | ✅ |
| `window_win32.cpp:458-459` | `std::swap(front_bitmap_, back_bitmap_);` / `std::swap(front_bits_, back_bits_);` | ✅ |
| `window_win32.cpp:979-982` | `SelectObject(mem_dc_, front_bitmap_); BitBlt(...front...SRCCOPY);` | ✅ |
| `test_view.cpp:269/:628/:768/:1308` | 四个测试名均正确（上一轮已核） | ✅ |

⇒ **文档内所有行号引用全部指向正确内容，零偏差。**

## 4. 其余结构项（复查）

- §3.1 编号：1-9 连续（L47/59/69/73/74/77/78/79/90），无"第 10 条"残留 ✅
- §3.1 第 1 条：符号定位为主（L51-55 三条 `body.find`）+ L56-60 行号警告 ✅
- §3.1 第 8 条：U4 代价对比表（含"选 B 需同时改写 :1611-1614"隐藏成本）✅
- §3.1 第 9 条：A-3 待 §8#3 裁决 + 变体探针事实 ✅
- §4：`test_ui.cpp` 改为符号定位、`test_view.cpp` 行号正确 ✅
- §7：W5 采信声明准确（我确未独立复跑 AI-2 的 probe-gate-run / probe_e2e）✅

## 5. 我的反思（第 3 条，覆盖全程，先于结论）

| # | 检查项 | 结论 | 偏差 | 纠正 | 证据 |
|---|---|---|---|---|---|
| 1 | 我曾报"工作树右移 7 行" | **错误** | 我把 `git diff --stat` 的"+127 总量"直接推成"目标行位移"，没有验证 hunk 位置 | 改用 `git grep -n` + 字节 LF 计数 + hunk 位置三法；确认零位移 | 本文件 §1 |
| 2 | 我的 HEAD 行号测量 | **也错**（得出 2581） | 我用 `git show \| PowerShell 重定向` 读 HEAD，被同一 GBK 伪影污染 | 改用 `git show` 落盘后 `[IO.File]::ReadAllBytes` + UTF8 解码；得 2588 | 本文件 §1 |
| 3 | 我是否把伪影当成"AI-2 的错" | 部分 | 我先指出其 2581 有误，但未意识到自己也用同一污染源；直到三轮交叉验证才定位根因 | 主动承认"我和 AI-2 错在同一根因"，并给出可复现的 delta=7 证据 | `consensus-review-3.md` §2 |
| 4 | 是否只核被点名的两处 | **不应如此** | 前几轮我只核当前争议点，未系统排查同类风险 | 本轮把 doc 引用**全部行号**用 UTF-8 方式重核（23 条），并先做"哪些文件有 GBK 风险"的筛查 | 本文件 §3 |
| 5 | 是否存在未修的偏差就宣称完成 | 无 | — | 每轮都以"还有 N 处待改"结尾，未提前宣称闭环 | `consensus-review.md`/`-2`/`-3` |

**本轮新增教训 9（写进我方记录）**：
发现一个"共同盲区"后，不能只修那一处；必须把同类判据（此处：所有行号引用）
做一次全量筛查，否则同类错误会以别的行号潜伏到执行阶段。
我本轮补做这件事，23 条引用全部通过。

## 6. 双审闭环条件

以上全部核对通过，我确认：

> **CONSENSUS-final.md 无残留偏差，双审闭环。**

## 7. 仍需遵守的局限（不变，不掩盖）

- §0 第 4 行（A-1/A-2/D1/H2/N4/N5/R5/R9-R14）红证由 AI-2 产出，我未独立复跑 → W5 采信。
- A-4/A-5 像素级未验 → W5。
- U4 的用户可见影响未做用户研究 → W5（但"文本 vs 行为"不一致本身已由产品自写 .rdp 实证）。
- 本核对的行号结论仅对当前 HEAD 与当前工作树成立；`test_ui.cpp` 仍可能被其他代理修改，
  执行阶段请按 §3.1 第 1 条的**符号定位**操作，不要依赖行号。
