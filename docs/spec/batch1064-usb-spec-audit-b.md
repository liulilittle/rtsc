# batch1064 — USB spec 裸参数越界审计（审计 B：UB 机理与运行时行为取证）

审计对象：`tools/rtsc_gui/main.cpp:929-937` 的 `--usb-spec` 解析。

```cpp
if (std::strncmp(a, "--usb-spec=", 11) == 0 ||
    std::strcmp(a, "--usb-spec") == 0) {
    usb_spec_arg = a + 11;   // 裸 --usb-spec 时越界
    have_usb_spec = true;
    remember_option(a);
    continue;
}
```

`"--usb-spec"` 长 10（索引 0..9，a[10]=='\0'），`a+11` 越过 NUL。

## 1. 机理取证（可复现 UB）

复现工程置于 `.tmp/`（不入库）：

- `usbspec_oob_repro.cpp`：精确 `malloc(strlen+1)=11`，读 `p+11`。
- `usbspec_oob_repro_argv.cpp`：两段相邻字符串布局，观察 `p+11` 落到下一串。
- `argv_layout_probe.cpp`：真实 argv 布局探针。

[BASH] 普通编译运行（MinGW g++ -O0 -g）：
```
literal len=10, p[10]=0(NUL), reading p+11 => []
joined followed by --save-rdp p[10]=0  (p+11) first bytes = [--save-rdp]
joined followed by X          p[10]=0  (p+11) first bytes = [X]
```

[BASH] MSVC `/fsanitize=address`（reproA_msvc_asan.exe）对等价 11 字节堆块读 `p+11`：
```
==60620==ERROR: AddressSanitizer: heap-buffer-overflow ... READ of size 1
0x...11b is located 0 bytes after 11-byte region [0x...110,0x...11b)
SUMMARY: AddressSanitizer: heap-buffer-overflow ...
==60620==ABORTING
```
静态 UB 被 ASan 动态证实。

[BASH] 真实 argv 布局（MSVC cl 14.44，产线同编译器；argvprobe_msvc.exe）：
```
AAA --usb-spec          -> a[10]=0 (a+11)=[]        bytes: 00 00 00 00 00 00 00 00 00 63
AAA --usb-spec --save-rdp NEXT -> (a+11)=[--save-rdp] bytes: 2d 2d 73 61 76 65 2d 72 64 70
--usb-spec ALL host     -> (a+11)=[ALL]              bytes: 41 4c 4c 00 68 6f 73 74 00
```
MSVC CRT 把 argv 单 NUL 紧邻打包，`a+11` **确定性落在下一个 argv 串的首字节**。这不是纯理论 UB，而是可控的相邻参数读取。

## 2. 进程级取证

[READ] 取值流向：
- `usb_spec_arg` 赋值 `main.cpp:933`
- `have_usb_spec` 合并 env/.rdp `main.cpp:1983-1987`：`usb_spec_arg_storage.empty()? nullptr : c_str()`
- gate 判定 `include/rtsc/usb/usb_gate.h:17-19`：`spec != nullptr && spec[0] != '\0'`
- 静态通道广告 `main.cpp:422-433`：`BuildStaticChannelNames(..., usb_redirect||..., ...)` 并打印 `static channels:` 行
- 用户态过滤 `usb_spec.cpp:30-67`（`Allows`），fail-closed（:1-2, :31, :44-47, :58）

[BASH] 起本地 `rtsc_server_host(:45002 --any-user --allow-any-credentials --test-pattern)` + `rtsc_gui headless --tls-insecure`，观察 stdout `static channels:`（drdynvc 在 = USB gate 开）：
```
--usb-spec=ALL              -> static channels: rdpdr cliprdr rdpsnd drdynvc   (gate开)
--no-usb                    -> static channels: rdpdr cliprdr rdpsnd           (gate关)
裸 --usb-spec 后跟 --frames -> static channels: rdpdr cliprdr rdpsnd drdynvc   (gate开)
裸 --usb-spec 后跟 --no-usb -> static channels: rdpdr cliprdr rdpsnd           (后者覆盖)
裸 --usb-spec --save-rdp    -> 无 static channels 行（save-rdp 提前 return）
```
补充决定性探针（修 A/B 张力，:45003）：
```
真·末尾 裸 --usb-spec（--seconds 放在其前）：static channels: rdpdr cliprdr rdpsnd       (gate关)
裸 --usb-spec 后跟 --frames 99999：            static channels: rdpdr cliprdr rdpsnd drdynvc (gate开)
```
**关键结论：裸形式越界读的方向是"参数布局依赖"的**——若裸标志真在末尾（a[11]=='\0'，a+11 为空串）gate 反而关；若后跟任意参数（a+11 命中下一 argv 串如 `--frames`/`--seconds`）gate 开。与机理探针（MSVC：末尾读空、后跟 `--save-rdp` 读 `--save-rdp`）完全一致。故 **fail-open 是"可因相邻参数意外放行"，而非"必然放行"**；static channels 的具体取值随布局/编译器/CRT 变化，不能作确定性验收红证（见 §5）。

`--save-rdp` 观察 devicestoredirect：裸 `--usb-spec --save-rdp <path>` 产出的 .rdp **无 devicestoredirect 字段**。[READ] `src/config/rdp_file.cpp:374-416` 的 `BuildSessionRdpFile` 不写该字段，`CarryConsumedSettings:418-482` 也不携带 → 任务提示设想的"rdp 读回区分越界值/空值"不可行（与审计 A §4 一致）。故采用 `static channels:` 行作为运行时红证信号。

## 3. 危害定级：真缺陷，中危，fail-open 方向

- 越界值流入 `usb_spec`（main.cpp:1983-1987），经 `UsbGateEnabled`（usb_gate.h:17-19：非空即开）决定 USB gate。
- **方向是参数布局依赖的**（双审交叉验证）：真·末尾裸标志读到空串 → gate 关；后跟任意参数读到该参数文本 → gate 开。故措辞为"**可因相邻参数意外放行 USB 重定向**"（fail-open 可能性），而非"必然放行"。
- 即便 gate 被意外打开，放大仍受两层限制，故定中危而非高危：
  1. `UsbSpecAllows`（usb_spec.cpp:30-67）fail-closed，非 `ALL`/合法 VID:PID 白名单的设备不匹配（:44-47, :58），只有恰好匹配相邻参数文本（如字面 `ALL`）的设备才放行。
  2. 读到 `--save-rdp`/`--frames` 等只开 gate 但无设备匹配。
- 另具"参数位置依赖"的隐蔽性：同一裸形式在不同参数顺序下结果不同，违反可预测性。
- 结论：不是纯理论 UB。是"输入/布局依赖的确定性越界读 + 可观察的 fail-open 可能性"，中危，应修。

## 4. 修复方案（最小改动）

推荐候选 (a)：删除裸形式匹配，让裸 `--usb-spec` 走 catch-all → `unsupported option` + EXIT=2。

```
file: tools/rtsc_gui/main.cpp
line 929-930, from:
    if (std::strncmp(a, "--usb-spec=", 11) == 0 ||
        std::strcmp(a, "--usb-spec") == 0) {
to:
    if (std::strncmp(a, "--usb-spec=", 11) == 0) {
```
并修正注释 `main.cpp:931-932`（"Complete token only" 对裸形式的表述同步删除/调整）。

理由：
- `a+11` 仅在 `strncmp("--usb-spec=",11)==0` 时执行，此时 a[10]=='='，UB 彻底消除。
- usage（main.cpp:274-276）只承诺 `--usb-spec=<spec> / --no-usb`，未承诺裸形式；契约外 `--long` 既定处置是 catch-all EXIT=2（:1247-1250），batch1063 判例同向。
- 相比候选 (b)（保留裸形式但安全写法给空 spec）：(a) 更 fail-closed——裸形式是非法输入，明确拒绝比"悄悄变成空 spec（no-usb）"更可诊断；且 (b) 需写 `usb_spec_arg = (a[10]=='=')? a+11 : ""`，而此分支只在 strncmp 命中时进入，a[10] 必为 '='，条件恒真，属于冗余防御。(a) 改动更小、语义更干净。
- 项目内无裸 `--usb-spec` 调用方（`mstsc_args.cpp:263/265` 只发带值，:267 发 `--no-usb`），删除裸匹配无回归风险。

## 5. 红证 / 变异

PRIMARY 红证（确定性，与相邻 argv 内容/布局无关；采纳审计 A 的纪律修正）：
`rtsc_gui h 3390 D u p 800 600 headless --usb-spec --save-rdp <tmp>` 当前 **rc==0 且写出 .rdp 文件** → 期望修复后 **rc==2 且 stdout 含 "unsupported option --usb-spec"**。这条不依赖 gate 开/关，恒红/恒绿。

SUPPLEMENTARY 运行时佐证（仅支撑"中危 fail-open 可能性"定级，**不作验收红证**）：起本地 server + headless GUI 观察 `static channels:` 是否含 drdynvc。方向随参数布局变化（真·末尾=关，后跟 `--frames`=开，见 §2），故不能用于可复现断言。

- 当前/未修：PRIMARY rc==0（RED）。
- 正控制：`--usb-spec=ALL` / `--no-usb` 均 rc==0 正常写文件 → 保持 GREEN。
- 变异 M1（删修复、恢复裸匹配）：PRIMARY rc==0 → RED。
- 变异 M2（改成候选 (b) 空 spec 守卫）：裸形式 rc==0（非拒绝）→ PRIMARY 断言 rc==2 时 RED（钉死"拒绝"语义，而非仅"不崩溃"）。
- 变异 M3（破坏带值匹配 `--usb-spec=`）：正控制 `--usb-spec=ALL` 行为改变 → RED。

CI 若不便于跑 `rtsc_gui` 进程：退化为源码结构断言（仿 `tests/test_connection_dialog.cpp:1793-1811` 读 main.cpp），断言 main.cpp 不再含 `std::strcmp(a, "--usb-spec") == 0` 且含 `strncmp(a,"--usb-spec=",11)` 单分支。

## 6. 同型排查（全 CLI `a + N` / `a[N]`）

唯一越界：`main.cpp:933`（本报告对象）。其余均受前缀/守卫保护：

| 位置 | 用法 | 结论 |
|---|---|---|
| :799 `--rdp-file=` | `a+11`，strncmp==0 命中（a[10]=='='） | 安全 |
| :870 `--save-rdp=` | `a+11`，前缀命中 | 安全 |
| :915 `--drives` | `(a[8]=='=')?a+9:""` 守卫，裸=空 | 安全 |
| :948/950 clipboard, :968/970 audio, :988/990 microphone, :1013/1015 camera | `a[N]=='='` 守卫 + ParseToggleValue | 安全 |
| :1044/1054/1062 `/v:` `/w:` `/h:` | strncmp 前缀命中，a+3 在冒号后 | 安全 |
| :1113 `--ui-debug-port=` | 前缀命中 | 安全 |
| :1128 bpp / :1147 bitmap-cache-dir | `a[N]=='='` 守卫或 `argv[++i]` | 安全 |
| :1226/1232/1238 gateway-trust/gateway/relay | strncmp 等号前缀命中 | 安全 |
| :1247 catch-all | `a[0]/a[1]/a[2]`，argv 串含 NUL，读在串内 | 安全 |

结论：`main.cpp:933` 是全 CLI 孤例，无其他同类越界。

## 证据索引
- 可执行文件：`build/ui-main/rtsc_gui.exe`、`build/ui-main/rtsc_server_host.exe`
- 复现源文件与日志：`.tmp/usbspec_oob_repro*.cpp`、`.tmp/argv_layout_probe.cpp`、`.tmp/asan_*.log`、`.tmp/g*_out.log`
- 关键源代码：`tools/rtsc_gui/main.cpp:929-937,422-433,1247-1250,1983-1987`、`include/rtsc/usb/usb_gate.h:17-19`、`tools/rtsc_gui/usb_spec.cpp:30-67`、`src/config/rdp_file.cpp:374-416`

审计 B 定案：真缺陷（中危，fail-open），推荐候选 (a)，与审计 A 结论一致。
