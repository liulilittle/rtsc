# batch1064 审计A（自顶向下：CLI 契约与 usage 承诺）— 裸 `--usb-spec` 应有语义与修复定案

审计对象：`tools/rtsc_gui/main.cpp:929-937` 的 `--usb-spec` 解析。
约束：本任务只研究与定案，禁止改产品/测试代码；本文件为唯一写入物。

---

## 0. 证据基线（操作性论断）

- `[READ:tools/rtsc_gui/main.cpp:274-276]` usage 原文：
  `  --usb-spec=<spec> / --no-usb: share local USB devices (spec like`
  `  'ALL' or 'VID:PID,VID:PID'); --no-usb clears the request. A`
  `  malformed token rejects the whole spec instead of widening it.`
- `[READ:tools/rtsc_gui/main.cpp:929-937]` 当前解析：`usb_spec_arg = a + 11;`，条件含
  `std::strcmp(a, "--usb-spec") == 0`（:930）。`"--usb-spec"` 长 10（索引 0..9，
  `a[10]=='\0'`），`a + 11` 跳过 NUL → 越界读。静态确认 UB。
- `[BASH:cd F:\rtsc; & .\build\ui-main\rtsc_gui.exe 127.0.0.1 3389 d u p --usb-spec --save-rdp <tmp>]`
  输出 `rtsc_gui: saved connection file '...'`，`EXIT=0`；保存的 .rdp 中
  **无** `devicestoredirect` 字段（见 §4）。
- `[READ:tools/rtsc_gui/usb_spec.cpp:30-31,69-71]` 空/NULL spec → `Allows`=false、
  `IsAll`=false（fail-closed，永不放宽）。
- `[READ:tools/rtsc_gui/main.cpp:1983-1987]` `have_usb_spec` 时
  `usb_spec = ...empty() ? nullptr : c_str()`；空 spec → gate 关（等价于 --no-usb）。

---

## 1. 应有语义推导（起点：usage 契约，不从实现反推）

**推导链条：**

1. **usage 的记号区分是刻意且项目内一致的。**
   - 布尔开关写作 `--clipboard[=true|false]` / `--audio[=true|false]` /
     `--microphone[=true|false]` / `--camera[=true|false]`（`[=...]` = 值可选，裸形式 = true）。
     `[READ:main.cpp:249,254,280-281]`
   - 取值开关写作 `--usb-spec=<spec>` / `--drives=<spec>` /
     `--bitmap-cache-dir=<dir>` / `--relay=host:port` / `--bpp=N` / `--ui-debug-port=N` /
     `--gateway=host:port` / `--gateway-trust=<64-hex SPKI>`（无 `[]`，`=` 后是必需值）。
     `[READ:main.cpp:245,268,272,274,277,279,285,289]`
   - 结论：`--usb-spec` 的 usage **未承诺裸形式**；裸 `--usb-spec` 是契约外拼写。
   - 佐证：既有审计 B `[READ:docs/spec/batch1063-audit-b.md:169-171]` 明确写
     “文档写 `--usb-spec=<spec>` 未承诺可选值”；本审计 A 前报告
     `[READ:docs/spec/batch1063-audit-a.md:237]` 亦记“usage 未承诺裸形式，故不是缺陷”。

2. **契约外 `--long` 选项的既定处置 = 拒绝（EXIT=2）。**
   `[READ:main.cpp:1243-1250]` catch-all：任何未被消费的 `--long` →
   `rtsc_gui: unsupported option %s` + `return 2`。
   batch1063 的先例：裸 `--clipboard`/`--audio` 曾被判为缺陷，**唯一理由**是 usage 用
   `[=true|false]` 承诺了裸形式（`[READ:docs/spec/batch1063-audit-a.md:230-233]`）。
   `--usb-spec` 无此承诺 → 拒绝是契约一致行为，不是缺陷。

3. **不能把裸形式解释成“ALL / 放开”。**
   usage :276 明写 `A malformed token rejects the whole spec instead of widening it.`；
   `[READ:usb_spec.cpp:1-2]` fail-closed 设计。缺值 = 不可构成白名单 → 绝不可放宽。
   候选 (c)「裸形式 = ALL」因此被否决（见 §6）。

**应有语义结论：候选 (b) — 裸 `--usb-spec` 应作为 unsupported option 拒绝（EXIT=2）。**
理由：契约mandatory值 + 无可选记号 + 项目 catch-all 策略 + fail-loud 优于静默/UB；
且与 batch1063「只有 usage 承诺裸形式才接受」的判例完全一致。

> 备选候选 (a)「空 spec 同义 / =no-usb」的讨论见 §2 与 §6：它是**可容忍的额外容错**
> （--drives 现状），但并非契约要求；作为修复会静默接受契约外输入，且红证不可达（§4）。

---

## 2. 同型开关裸形式一致性结论

| 开关（usage 行） | 解析行 | 裸形式语义 | 有无 OOB | 与裸 `--usb-spec` 关系 |
|---|---|---|---|---|
| `--drives=<spec>` (:272) | `:913-922` | `(a[8]=='=') ? a+9 : ""` → **空 spec = no-drives** | 无（有守卫） | 最近的同批兄弟；**容忍**裸形式但 usage 同样未承诺 |
| `--usb-spec=<spec>` (:274) | `:929-937` | 当前 UB；应有 = **拒绝** | **有（`a+11`）** | 本缺陷 |
| `--clipboard[=...]` (:280) | `:944-963` | 裸 = true（`a[11]=='='` 守卫） | 无 | 布尔类，usage 明确承诺裸形式，语义不同类 |
| `--audio[=...]` (:281) | `:964-983` | 裸 = true（`a[7]=='='` 守卫） | 无 | 同上 |
| `--microphone[=...]` (:249) | `:984-1002` | 裸 = true（`a[12]=='='` 守卫） | 无 | 同上 |
| `--camera[=...]` (:254) | `:1009-1027` | 裸 = true（`a[8]=='='` 守卫） | 无 | 同上 |

**一致性结论：**
- 布尔类 4 个开关的裸形式=开启是 **usage 明示契约**（`[=true|false]`），与 usb-spec 不可类比。
- `--drives` 与 `--usb-spec` 是同批（同一提交 `f7b8d97`）结构相同的取值开关；`--drives`
  对裸形式采用**安全守卫→空 spec**，而 `--usb-spec` 漏写守卫。二者的差异是**实现缺陷**
  而非契约差异。
- 因此存在两条可行修复路径：对齐 `--drives` 的“容忍为空”(a)，或按契约“拒绝”(b)。
  §1 的契约推导选择 (b)；(a) 作为反证记录在 §6。

---

## 3. 修复方案（精确行 + 代码形态）

**方案 (b) — 删除裸形式匹配，让契约外输入落到既有 catch-all：**

`tools/rtsc_gui/main.cpp:929-933` 改为：

```cpp
        if (std::strncmp(a, "--usb-spec=", 11) == 0) {
            // usage: --usb-spec=<spec>; the value is mandatory. A bare
            // --usb-spec is out of contract and falls through to the
            // unsupported-option rejection below (never read past the NUL).
            usb_spec_arg = a + 11;
            have_usb_spec = true;
            remember_option(a);
            continue;
        }
```

即：**删除原 :930 的 `|| std::strcmp(a, "--usb-spec") == 0`**；:931-932 注释随之更正。
其余（:934-937 `have_usb_spec`/`remember_option(a)`/`continue`、:938-943 `--no-usb`）不动。

满足四项判据：
- **消除 UB**：`a+11` 仅在 `strncmp(a,"--usb-spec=",11)==0` 为真时执行，此时 `a[10]=='='`，读数在界内。
- **符合 usage 契约**：裸形式未被承诺 → 拒绝；带值形式行为完全不变。
- **最小改动**：净删 1 行 + 注释；无新增分支、无新依赖、无接口变化。
- **无副作用**：项目内无裸 `--usb-spec` 调用方（`[BASH:grep]`：`mstsc_args.cpp:263,265` 只发
  `--usb-spec=<值>`；:267 发 `--no-usb`）；所有文档化调用流不受影响。

**动态配置能力**：本开关无 env/options 动态渠道（`RTSC_REDIRECT_USB` 是独立 env，
`[READ:main.cpp:1976-1987]`），修复不触及任何动态配置面，无阉割风险。

---

## 4. 红证设计与变异方案

### 4.1 关键约束（决定红证形态）
任务提示设想“空 spec 同义”时用 `.rdp` 读回区分越界值与空值。实测**不可行**：
`[READ:src/config/rdp_file.cpp:374-416]` `BuildSessionRdpFile` 不写 `devicestoredirect`；
`[READ:src/config/rdp_file.cpp:418-482]` `CarryConsumedSettings` 不携带该字段；
`[BASH]` §0 实测保存的 .rdp 无该字段。`--save-rdp` 模式在连接前返回，USB gate 的
隐私公告/通道广告（`[READ:main.cpp:2649,2874,4027-4035]`）也不会打印。
→ 结论：**若选 (a)，进程级 `.rdp` 读回红证不可达**（需真实服务器握手，W5）；
这一事实本身也是选择 (b) 的务实理由（(b) 的红证是纯进程级、确定性的）。

### 4.2 (b) 的可证伪红证（推荐）
沿用 `tests/gui_cli_check.cmake` 既有风格（`:17-50` 的 `check_output` + `execute_process`）：

新增 CASE `usb_spec_bare_rejected`：

1. 主断言（区分接受/拒绝）：
   ```
   execute_process(COMMAND <GUI> 127.0.0.1 3389 d u p --usb-spec --save-rdp <tmp>
                   RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 25)
   ```
   - 期望 `rc == 2`，输出含 `unsupported option --usb-spec`，不含 `saved connection file`。
   - **红（当前/变异）**：修复前 `rc == 0` 且输出 `saved connection file`（§0 实测）→ 断言失败。
   - **绿（修复后）**：`rc == 2` + 上述文本 → 通过。
2. 正控制（防“把所有 --usb* 都拒绝”的假绿）：
   - `--usb-spec=ALL --save-rdp <tmp>` → `rc == 0` 且生成文件。
   - `--usb-spec=VID_1234&PID_5678 --save-rdp <tmp>` → `rc == 0`。
   - `--no-usb --save-rdp <tmp>` → `rc == 0`（--no-usb 分支 :938-943 未动）。
   - `--usb-spec=ALL --no-usb --save-rdp <tmp>` → `rc == 0`（验证 last-wins 不变）。
3. 负控制（防误放前缀/空值）：
   - `--usb-spec= --save-rdp` → 这是**带 `=` 的空值**，契约内（`strncmp` 匹配），
     当前与修复后都 `rc == 0`、空 spec→gate 关。本 CASE **不**要求拒绝它；
     仅作为“(b) 不误伤契约内空值”的回归锚点。

### 4.3 变异测试（强制第16条：改坏关键判定必须全红，恢复全绿）
- **M1（恢复缺陷）**：把 :930 的 `|| std::strcmp(a, "--usb-spec") == 0` 加回 →
  裸形式再次被接受 → 主断言 `rc` 变回 0 → **RED**。
- **M2（改坏为候选 a）**：加回裸匹配且把值改为
  `usb_spec_arg = (a[10]=='=') ? a+11 : "";` → 裸形式被接受为空 spec → 主断言仍 `rc==0` → **RED**。
  M2 证明该断言真正钉住“拒绝”语义，而非仅钉住“不崩溃”。
- **M3（误伤带值形式）**：把 `strncmp(a,"--usb-spec=",11)` 改成恒不匹配 →
  正控制 1/2/4 全部 `rc==2` → **RED**（证明正控制有效）。
- 恢复方案 (b) 代码后重跑：主断言 + 全部正/负控制 **GREEN**。

### 4.4 影响范围（改哪些→跑哪些）
- 改动仅 `tools/rtsc_gui/main.cpp` 的参数解析分支 → 跑 `gui_cli_check.cmake` 的
  `usb_spec_bare_rejected`（新增）及既有 `clipboard_audio_positive_forms`、
  `microphone_camera_positive_forms`（回归相邻开关）。
- 源码锚点：`tests/test_ui.cpp:4477-4481` 已锁定 usage 字面量（含 `--drives`），
  未包含 `--usb-spec` 文本 —— 修复不改 usage，故该锚点无需变更，也不作为本缺陷红证。
- C0：改码后必须编译 `rtsc_gui`（零错零警），由执行 AI 完成；本审计禁止改码，标 W5。

---

## 5. 同型排查：`=` 值开关全量枚举（step 5）

逐条（均在 `usage()` :215-297 出现，解析在 main.cpp）：

| # | 开关 | usage 行 | 解析行 | 裸形式是否 OOB | 结论 |
|---|---|---|---|---|---|
| 1 | `--bpp=N` | :245 | :1122-1144 | 否 | 裸且缺值 → :1122-1125 显式“requires a value” EXIT=2；有值走 `argv[++i]`。安全 |
| 2 | `--microphone[=...]` | :249 | :984-1002 | 否 | `a[12]=='='` 守卫，裸=true。安全 |
| 3 | `--camera[=...]` | :254 | :1009-1027 | 否 | `a[8]=='='` 守卫，裸=true。安全 |
| 4 | `--bitmap-cache-dir=<dir>` | :268 | :1145-1151 | 否 | 仅 `=` 前缀或 `argv[++i]`；裸且缺值 → catch-all EXIT=2。安全 |
| 5 | `--drives=<spec>` | :272 | :913-922 | 否 | `a[8]=='='` 守卫，裸=空spec。安全（与 usb-spec 的唯一同型可控项） |
| 6 | `--usb-spec=<spec>` | :274 | :929-937 | **是** | **`usb_spec_arg=a+11` 无守卫 → 唯一裸形式 OOB** |
| 7 | `--relay=host:port` | :277 | :1237-1241 | 否 | 仅 `strncmp(--relay=,8)`；裸 → catch-all EXIT=2 |
| 8 | `--ui-debug-port=N` | :279 | :1112-1120 | 否 | `=` 形式或 `argv[++i]`（带越界检查）；裸缺值 → catch-all |
| 9 | `--clipboard[=...]` | :280 | :944-963 | 否 | `a[11]=='='` 守卫，裸=true。安全 |
| 10 | `--audio[=...]` | :281 | :964-983 | 否 | `a[7]=='='` 守卫，裸=true。安全 |
| 11 | `--gateway=host:port` | :285 | :1231-1236 | 否 | 仅 `=` 前缀；裸 → catch-all EXIT=2 |
| 12 | `--gateway-trust=<hex>` | :289 | :1225-1230 | 否 | 仅 `=` 前缀；裸 → catch-all EXIT=2 |
| 附 | `--rdp-file=<path>` / `--save-rdp=<path>` | :221/:224 | :798-799 / :869-873 | 否 | `=` 前缀匹配后才 `a+11`；裸走 `argv[++i]`/缺值检查。安全 |

**全量结论：usage 中所有 `=值` 开关里，裸形式 OOB 仅 `--usb-spec` 一处。**
`--drives` 是最接近的同型项且安全，可作为修复参照但**不是**必须对齐的契约。

---

## 6. 反证（考虑过但否决的方案）

1. **候选 (a)：裸 = 空 spec（对齐 `--drives` 守卫：`usb_spec_arg=(a[10]=='=')?a+11:""`）。**
   否决理由：①usage 未承诺裸形式，`--drives` 的容忍是额外容错而非契约（§1）；
   ②静默接受契约外输入，违背 batch1063「只有 usage 承诺才接受」判例；
   ③其红证在 `--save-rdp` 下不可达（§4.1），需真实服务器握手才能区分越界值与空值（W5）；
   ④与 (b) 相比，(b) 同样满足四项修复判据且红证确定性强。
   *保留意见*：若父代理裁定“对齐同批兄弟、零回归”优先于“严格契约”，(a) 是唯一合规替代，
   但必须改用结构级红证（见下）。
2. **候选 (c)：裸 = ALL（放开全部 USB）。** 否决：`usage:276` “never widen” +
   `usb_spec.cpp:1-2` fail-closed；隐私与安全问题，绝不可取。
3. **改 usage 承诺裸 `--usb-spec`（文档补丁）。** 否决：本批目标是消除 UB/安全，
   且裸形式无合理正向语义（空=off，反而误导）；扩大文档面，违反最小改动。
4. **只加注释/不加判据。** 否决：UB 仍在，不可证伪。
5. **用 `.rdp` 读回做 (a) 红证。** 否决（§4.1）：save 路径根本不写 `devicestoredirect`，
   断言恒假，属“假测试”；若强做只能标 W5。
6. **ASan/UBSan 编译运行做红证。** 否决：argv 字符串在 CRT 中通常连续分配，越界字节可能
   落在相邻 argv 内，ASan 不保证报界；构建成本高，不如 (b) 的 EXIT 断言确定。
7. **把 `--usb-spec` 改成空格分隔取值（`--usb-spec <spec>`）。** 否决：与 usage `=<spec>`
   冲突，且与所有同型开关不一致，扩大改动面。

> 若最终裁定为 (a)：红证改为**源码结构断言**（仿 `tests/test_ui.cpp:4470-4481` 读取
> `main.cpp` 文本），断言 `--usb-spec` 分支含 `(a[10] == '=') ? a + 11 : ""`；
> 变异（去掉守卫 / 改回 `a+11`）→ RED，恢复 → GREEN。此断言可证伪且无需服务器。

---

## 7. 反思（强制第9条：覆盖全程，先于结论）

**检查项（逐项核对）：**
- usage 原文逐字 READ（:215-297），`=<spec>` vs `[=...]` 区分已定位；✓
- 同型 6 个开关 + 附属 2 个的解析行逐条 READ，裸形式守卫索引逐一核算；✓
- 三个候选语义均给出推导/否决理由，起点为 usage 而非实现；✓
- 修复给出精确 file:line 与代码形态，四项判据逐条对照；✓
- 红证给出可执行断言、可复现命令、M1/M2/M3 变异如何变红；✓
- 同型全量枚举 12+2 项，逐条结论；✓
- 反证 7 项；✓
- 未改产品/测试代码（仅写本文档 + 临时 .rdp 于 Temp，未入仓）；`git status` 中
  `tools/rtsc_gui/main.cpp` 的 M 是**他代理既有**改动，非本次（见 §8 W5）；✓

**偏差与纠正：**
1. 初判倾向 (a)（受 :931-932 “same rule as --drives” 影响）。纠正：重读该注释实际指向
   `remember_option` 的回放规则，非“接受裸形式”；且 batch1063-audit-b:169-171 明确
   “usage 未承诺可选值”。改判 (b)。
2. 曾设想用 `.rdp` 读回做 (a) 红证。纠正：实测 save 路径不写 `devicestoredirect`
   （rdp_file.cpp:374-416/418-482），该断言会恒假 → 记录为反证 #5，并把 (b) 的
   进程级 EXIT 红证作为推荐。
3. `rg` 不可用（BASH 报 CommandNotFoundException），改用内置 grep 工具完成全量枚举；
   这是工具用法问题，不影响结论。

**教训：**
- “被容忍的未文档行为”≠“契约承诺”；判断裸形式语义要看 usage 是否用 `[=...]`，而不是看
  兄弟开关是否恰好接受。
- 设计红证前必须先确认“被读回的字段真的会被写出”，否则会造出恒假/恒真的假测试。
- 成员会话 ID 必须逐字复制（父代理已更正 B 的 ID）；本审计已改用真实 ID 并互告。

**未验证（W5）：**
- 本角色禁止改码，未编译、未跑修复后绿证（C0 由执行 AI 完成）。
- 裸形式 OOB 的实际取值/崩溃未做运行时可观测验证（§0 仅证 EXIT=0 + 无 devicestoredirect）。
- 与审计 B 的多轮磋商尚在进行；最终一致性报告将在收敛后 relay parent。
- `git status` 显示 `tools/rtsc_gui/main.cpp` 为 M（多代理共享未提交态）；无法从本角色
  区分哪些改动属于本次任务，本次**未触碰**该文件，基线比对只用只读 git/read。

---

## 8. 证据索引
- `[READ:F:\rtsc\tools\rtsc_gui\main.cpp:215-297,738-793,794-943,944-1027,1100-1242,1243-1250,1966-1999,1820-1893,2200-2238]`
- `[READ:F:\rtsc\tools\rtsc_gui\usb_spec.cpp:1-74]`
- `[READ:F:\rtsc\tools\rtsc_gui\mstsc_args.cpp:245-267]`
- `[READ:F:\rtsc\src\config\rdp_file.cpp:255-289,374-416,418-482]`
- `[READ:F:\rtsc\tests\gui_cli_check.cmake:17-50,167-322]`
- `[READ:F:\rtsc\tests\test_ui.cpp:4470-4494]`
- `[READ:F:\rtsc\docs\spec\batch1063-audit-a.md:230-255]`
- `[READ:F:\rtsc\docs\spec\batch1063-audit-b.md:169-171]`
- `[BASH:cd F:\rtsc; & .\build\ui-main\rtsc_gui.exe 127.0.0.1 3389 d u p --usb-spec --save-rdp <tmp>; EXIT=0; 无 devicestoredirect]`
