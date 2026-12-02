# 遗留阻塞 `pending_channels` 实证报告（AI-1，审计写域内）

## 结论摘要

父代理转述「tests/test_rdpusb.cpp 引用 RdpUsbClient::pending_channels，但 HEAD 就没有该成员，全量构建因此失败」
——**前半句成立，后半句不成立**：
- ✅ 工作树当前确实编译失败（我实测 `EXIT=2`，4 处 `C2039`）
- ❌ **HEAD 原版可编译通过**（我实测 `EXIT=0`，0 error）
- ⚠️ 阻塞来自**他人未提交的 batch941 改动新增的 4 个 test**，不是 HEAD 缺陷
- ⚠️ **待修文件不在 E1-E4 任一写域内** → 无人拥有修复权

---

## ① 查问题（P 探针红证）

**探针 1：编译工作树当前 test_rdpusb.cpp**

```
[BASH: cl /nologo /EHsc /std:c++20 /utf-8 /MD /O2 /W0 /I include /I src\channel /I src\proto /I tests /c tests\test_rdpusb.cpp]
COMPILE_EXIT=2
tests\test_rdpusb.cpp(1761): error C2039: "pending_channels": 不是 "rtsc::channel::RdpUsbClient" 的成员
tests\test_rdpusb.cpp(1787): error C2039: "pending_channels": 不是 "rtsc::channel::RdpUsbClient" 的成员
tests\test_rdpusb.cpp(1820): error C2039: "pending_channels": 不是 "rtsc::channel::RdpUsbClient" 的成员
tests\test_rdpusb.cpp(1828): error C2039: "pending_channels": 不是 "rtsc::channel::RdpUsbClient" 的成员
total error lines = 16   (4 × C2039 及其级联 C2737/C3536/C2660)
```
证据文件：`evidence\batch942-audit-a\review-blocker\compile-probe.log`

**探针 2（决定性反证）：编译 HEAD 原版 test_rdpusb.cpp**

```
[BASH: git show HEAD:tests/test_rdpusb.cpp > test_rdpusb_HEAD.cpp]
  size=172673 B
[BASH: cl ... /c test_rdpusb_HEAD.cpp]
HEAD_COMPILE_EXIT=0
errors=0
```
证据文件：`evidence\batch942-audit-a\review-blocker\compile-HEAD.log`

⇒ **HEAD 是干净的**。父代理「HEAD 就没有该成员因此构建失败」的因果链不成立，
真正的成因是工作树里未提交的新增测试。

---

## ② ROOTCAUSE

### 2.1 阻塞点（精确到行）

```
[BASH: 工作树 test_rdpusb.cpp 中 4 个 C2039 所在测试]
  L1761 属于 rdpusb_client_add_device_rejects_control_send_failure
  L1787 属于 rdpusb_client_add_device_rejects_create_send_failure
  L1820 属于 rdpusb_client_add_device_send_failure_rolls_back_open_channel
  L1828 属于 rdpusb_client_add_device_send_failure_rolls_back_open_channel
```

### 2.2 这 4 个测试从哪来（不是 HEAD，也不在 HEAD）

```
[BASH: git diff -U0 -- tests/test_rdpusb.cpp | grep '^\+RTSC_TEST']
+RTSC_TEST(drdynvc_reliable_sender_failure_is_reported)
+RTSC_TEST(drdynvc_reliable_caps_failure_does_not_mark_transport_ready)
+RTSC_TEST(drdynvc_reliable_server_create_failure_does_not_open_channel)
+RTSC_TEST(drdynvc_partial_reliable_send_failure_is_not_success)
+RTSC_TEST(drdynvc_reliable_create_failure_does_not_leave_pending_channel)
+RTSC_TEST(drdynvc_reliable_close_failure_preserves_open_channel)
+RTSC_TEST(rdpusb_client_add_device_rejects_control_send_failure)      <- C2039
+RTSC_TEST(rdpusb_client_add_device_rejects_create_send_failure)       <- C2039
+RTSC_TEST(rdpusb_client_add_device_send_failure_rolls_back_open_channel) <- C2039 ×2
+RTSC_TEST(rdpusb_client_io_control_overflow_close_failure_is_observable)
[BASH: git diff --numstat -- tests/test_rdpusb.cpp]  240  0
[BASH: git status --porcelain -- tests/test_rdpusb.cpp]  " M tests/test_rdpusb.cpp"
```
⇒ 10 个新增测试、+240 行、**全部未提交**，属其他代理的 batch941 工作。
其中 3 个 `rdpusb_client_*_send_failure` 系列调用了不存在的 `RdpUsbClient::pending_channels()`。

### 2.3 成员确实不存在（但只对 RdpUsbClient 而言）

```
[BASH: git grep -n 'pending_channels' HEAD -- include/rtsc/channel/rdpusb_client.h]
  0 matches                       <- RdpUsbClient 无此成员
[BASH: git grep -n 'pending_channels' HEAD -- src/channel/rdpusb_client.cpp]
  0 matches                       <- 无实现

[BASH: 对比 —— 同样名字在别处是存在的]
  include/rtsc/channel/drdynvc_client.h:158:  size_t pending_channels() const { return pending_.size(); }
  include/rtsc/proto/drdynvc.h:166:          size_t pending_channels() const { return state_.size(); }
```
⇒ 我核对了工作树全部 18 处调用的接收者类型：
| 接收者 | 次数 | 实际类型 | 是否有该成员 |
|---|---|---|---|
| `t` | 13 | `DrdynvcClient`（L681/837/1007/1356/2017/2973/3000/3021/3313 声明） | ✅ 有 |
| `transport` | 1 | `DrdynvcClient&` 形参 | ✅ 有 |
| **`client`** | **4** | **`RdpUsbClient`**（L1750/1773/1806 声明） | ❌ **无** |
⇒ 只有新增测试的 4 处 `client.` 调用是错的；13 处 `t.` 与 1 处 `transport.` 全部正确。
证据文件：`evidence\batch942-audit-a\review-blocker\scope.txt`

### 2.4 现有可用的替代接口

```
[READ: include/rtsc/channel/rdpusb_client.h:78]
  size_t device_count() const { return devices_.size(); }
[READ: include/rtsc/channel/rdpusb_client.h:136-140 附近] control_channel_open() / last_device_channel()
```
新增测试想断言的是「AddDevice 失败后不应留下悬挂 channel」。
`RdpUsbClient` 当前**没有**暴露「待决 channel 数」的观察点，
所以要么补该成员（改产品头/实现），要么改测试用 `control_channel()`/`last_device_channel()` 重新表达。

---

## ③ 方案

### 3.1 两个方向

**方案 A（补产品接口，语义最贴测试意图）**
在 `include/rtsc/channel/rdpusb_client.h` 加：
```cpp
// Number of dynamic channels opened but not yet confirmed by the server
// (ADD_DEVICE acknowledged). Diagnostics for failure-rollback paths.
size_t pending_channels() const { return pending_channels_; }
```
并在 `src/channel/rdpusb_client.cpp` 的 `AddDevice` 成功/回滚处维护该计数。
- 代价：改产品头 + 实现（**不在 E1-E4 任何写域**）
- 风险：新增计数器需在 `Reset()` 里清零，否则跨重连泄漏

**方案 B（改测试，只动测试文件）**
把 4 处 `client.pending_channels() == 0/1` 改写为现有可观测量的等价断言：
- `client.control_channel() == 0`（控制通道未开）
- `client.last_device_channel() == 0`（无设备通道）
- `client.device_count() == 0`（无已公告设备）
- 配合 `client.add_device_count()` / `channel_created_count()` 的差值，
  可表达「SHOULD 打开但失败 → 计数未增」的语义。
- 代价：只改 `tests/test_rdpusb.cpp`（+240 行里 4 行）
- 风险：语义稍弱于「pending」原意，需作者确认可接受

**推荐 B**：不动产品接口、且能立即解锁全量构建；A 作为后续增强另立项。
但**最终取舍应由该批次的作者/owner 决定**，因为这不属我的写域，也不属 E1-E4。

### 3.2 治理问题（必须上报）

```
[BASH: 写域对照]
E1 = src/ui/*, tests/test_ui.cpp, tests/test_d2d_render_path.cpp
E2 = src/client/view.cpp, src/client/resample.*, include/rtsc/client/view.h, tests/test_view.cpp, docs/spec/scaling-evidence.md
E3 = src/client/graphics.cpp, include/rtsc/client/graphics.h, tests/test_graphics.cpp, tests/test_present_path.cpp
E4 = tools/rtsc_gui/main.cpp, tests/test_gui_debug.cpp

待修文件：tests/test_rdpusb.cpp（+ 视方案 A 还需 include/ 与 src/channel/rdpusb_client.*）
⇒ 均不在 E1-E4 任一写域内。
```
⇒ **没有任何执行代理有权修它**。若不指派，最终验收的全量构建会永远红。

### 3.3 与 E1/E4 的关系（澄清，防止误派）

- E1 声明「全量构建被他人未提交的 test_rdpusb.cpp 阻断，非 E1 写域」→ **成立**，我核实过 E1 未碰该文件。
- E4 被授权 files 是 `tools/rtsc_gui/main.cpp` + `tests/test_gui_debug.cpp` → **也不含** test_rdpusb.cpp。
- 因此父代理说「E4 还在解锁另一个真实遗留阻塞」——**E4 按写域无权解锁它**，这是派工口径的偏差。

---

## ④ 协商

| 项 | 状态 |
|---|---|
| 缺陷是否真实存在 | ✅ 已实证（工作树编译 EXIT=2，4× C2039） |
| 是否为 HEAD 缺陷 | ❌ 不是（HEAD 编译 EXIT=0，0 error） |
| 是否为 batch941 未提交改动引入 | ✅ 是（10 个新测试、+240 行、未提交） |
| 是否影响全量构建 | ✅ 是（`rtsc_rdpusb_tests.exe` 目标存在，`build.ninja` 已注册） |
| 归属 | ❌ 不在 E1-E4 任一写域 |

**待 owner 决策**：
1. 采用方案 A 还是 B；
2. 指派哪个执行代理（现有 E1-E4 都无权限，需新增写域或授权给对应批次作者）。

---

## 我的局限（W5，不掩盖）

- 我只验证了**编译**失败，未运行 `rtsc_rdpusb_tests`（无法运行，因为不编译）。
  如果采用方案 B 改写断言，需要新测试**能真正抓住**「AddDevice 失败后留悬挂 channel」这一回归——
  我不能保证方案 B 的等价断言强度，这一点需作者评估，属 W5。
- 未核查这 10 个新测试的其余 7 个是否也有其他问题（超出本次阻塞范围）。
- 未验证「全量构建」的完整失败清单：我只隔离编译了 test_rdpusb.cpp，
  没有跑 `cmake --build F:\rtsc\build\ui-main`（那会受 E2/E3 并行中间态干扰，结论会不干净）。

## 证据文件清单

```
evidence\batch942-audit-a\review-blocker\compile-probe.log    工作树编译：EXIT=2，16 行错误
evidence\batch942-audit-a\review-blocker\compile-HEAD.log     HEAD 编译：EXIT=0，0 错误
evidence\batch942-audit-a\review-blocker\scope.txt            18 处调用的接收者类型分布
evidence\batch942-audit-a\review-blocker\test_rdpusb_HEAD.cpp  HEAD 原版副本（172673 B）
evidence\batch942-audit-a\review-blocker\scope_pending_channels.ps1  取证脚本
```
