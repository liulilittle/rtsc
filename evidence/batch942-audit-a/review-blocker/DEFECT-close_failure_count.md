# 缺陷：close_failure_count 声明+测试但从未实现（四步形态）

发现时间：2026-12-02 01:39（E1 P1 复核期间，跑 `rtsc_rdpusb_tests` 时发现）
归属：**不在 E1-E4 任一写域**（`include/rtsc/channel/rdpusb_client.h`、`src/channel/rdpusb_client.cpp`、`tests/test_rdpusb.cpp`）

---

## ① 查问题（P 探针红证）

```
[BASH: set RTSC_TEST_FILTER=rdpusb_client_io_control_overflow_close_failure_is_observable && build\ui-main\rtsc_rdpusb_tests.exe]
filter: rdpusb_client_io_control_overflow_close_failure_is_observable
[ RUN  ] rdpusb_client_io_control_overflow_close_failure_is_observable
  FAIL F:\rtsc\tests\test_rdpusb.cpp:2520  client.close_failure_count() == static_cast<unsigned>(1) (got 0, want 1)
[ FAIL ] rdpusb_client_io_control_overflow_close_failure_is_observable

1 tests, 7 checks, 1 failing tests, 1 failed checks
EXIT=1
```
证据：`evidence\batch942-audit-a\review-blocker\red-close-failure.txt`

```
[BASH: build\ui-main\rtsc_rdpusb_tests.exe（全量）]
FAIL F:\rtsc\tests\test_rdpusb.cpp:2520  client.close_failure_count() == 1 (got 0, want 1)
143 tests, 772 checks, 1 failing tests, 1 failed checks
EXIT=1
```
证据：`evidence\batch942-audit-a\review-blocker\run-rdpusb.txt`

⇒ `rtsc_rdpusb_tests` 当前是**红的**，会阻断最终全量验收。

---

## ② ROOTCAUSE

### 2.1 接口已声明，但全仓无任何写入点

```
[READ: include/rtsc/channel/rdpusb_client.h:105-107]
    // Dynamic-channel close requests refused by the reliable sender. The
    // affected local mapping is retained so a caller can retry cleanup.
    unsigned close_failure_count() const { return close_failure_count_; }

[READ: include/rtsc/channel/rdpusb_client.h:180]
    unsigned close_failure_count_ = 0;
```

```
[BASH: git grep -n 'close_failure_count_' -- .]
include/rtsc/channel/rdpusb_client.h:107:    unsigned close_failure_count() const { return close_failure_count_; }
include/rtsc/channel/rdpusb_client.h:180:    unsigned close_failure_count_ = 0;
⇒ 只有声明与访问器，**零个写入点**（`++`/`=` 均不存在）
```
⇒ 计数器恒为 0，访问器永远返回 0。

### 2.2 该计入的位置：CloseChannel 的 bool 返回值被丢弃

```
[READ: include/rtsc/channel/drdynvc_client.h:129]
    bool CloseChannel(uint32_t channel_id);
```

```
[READ: src/channel/rdpusb_client.cpp:491-496]  溢出路径
    if (output.size() > req.output_buffer_size) {
        // [MS-RDPEUSB] 2.2.6.3: the device returned more data than the server
        // allowed, so the client MUST terminate the dynamic virtual channel.
        ++io_control_overflow_count_;
        if (transport_ != nullptr) transport_->CloseChannel(channel_id);   <- 忽略 bool
        return;
    }
```

三处调用全部丢弃返回值：
```
[BASH: git grep -n 'transport_->CloseChannel' -- src/channel/rdpusb_client.cpp]
src/channel/rdpusb_client.cpp:129:        transport_->CloseChannel(channel_id);
src/channel/rdpusb_client.cpp:398:        transport_->CloseChannel(it->second.channel_id);
src/channel/rdpusb_client.cpp:495:        if (transport_ != nullptr) transport_->CloseChannel(channel_id);
```

### 2.3 次要缺陷：Reset() 未清零该计数器

```
[BASH: Reset() 的清零清单 src/channel/rdpusb_client.cpp:63-73]
channel_created_count_ = 0;
add_virtual_channel_count_ = 0;
add_device_count_ = 0;
transfer_in_count_ = 0;
transfer_out_count_ = 0;
urb_completion_count_ = 0;
no_ack_urb_count_ = 0;
io_control_count_ = 0;
io_control_completion_count_ = 0;
io_control_overflow_count_ = 0;
retract_device_count_ = 0;
⇒ 缺 close_failure_count_ = 0;
```
⇒ 即使补了自增，跨重连（auto-reconnect）也会把上一会话的计数带过来。

### 2.4 归因（不是 HEAD 缺陷）

```
[BASH: git grep -n 'close_failure_count' HEAD -- tests/test_rdpusb.cpp include/rtsc/channel/rdpusb_client.h src/channel/rdpusb_client.cpp]
⇒ 0 matches —— HEAD 完全没有这个符号

[BASH: git status --porcelain -- tests/test_rdpusb.cpp include/rtsc/channel/rdpusb_client.h src/channel/rdpusb_client.cpp]
 M tests/test_rdpusb.cpp
 M include/rtsc/channel/rdpusb_client.h
 M src/channel/rdpusb_client.cpp

[BASH: git diff -U1 -- include/rtsc/channel/rdpusb_client.h]
+    unsigned close_failure_count() const { return close_failure_count_; }
+    unsigned close_failure_count_ = 0;
```
⇒ 与 01:36 修复 `pending_channels` 的是**同一批未提交改动**（同一次 diff 内同时出现 `pending_channels` 与 `close_failure_count`）。
⇒ 该批次补了 `pending_channels`（已实现，我实测 3 个测试转绿），但 `close_failure_count` **只补了声明与测试，漏了实现**。

---

## ③ 方案

最小实现（三处）：

```cpp
// src/channel/rdpusb_client.cpp:491-496  溢出路径
if (output.size() > req.output_buffer_size) {
    ++io_control_overflow_count_;
    if (transport_ != nullptr && !transport_->CloseChannel(channel_id)) {
        // Close refused by the reliable sender: keep the local mapping so a
        // caller can retry cleanup ([MS-RDPEUSB] 2.2.6.3).
        ++close_failure_count_;
        return;
    }
    return;
}
```
```cpp
// src/channel/rdpusb_client.cpp:129  OnChannelClosed 路径（同样丢弃了 bool）
if (!transport_->CloseChannel(channel_id)) ++close_failure_count_;
```
```cpp
// src/channel/rdpusb_client.cpp Reset()，在 retract_device_count_ = 0; 之后补
close_failure_count_ = 0;
```

**注意**：文件名与语义必须和头文件注释一致——
"Dynamic-channel close requests refused by the reliable sender. The affected local
mapping is retained so a caller can retry cleanup."
即：**只有 CloseChannel 返回 false 才计入**，且不清除本地映射。若实现成"总是清除映射"，会与注释语义相反。

**验证方式**（先红后绿）：
1. 现存测试 `rdpusb_client_io_control_overflow_close_failure_is_observable` 应从 FAIL 转 OK；
2. 变异：把 `!transport_->CloseChannel(...)` 改回无条件调用 → 该测试必须重新 FAIL（证明测试在判别实现，不是在判别常量）；
3. 补一条 Reset 断言（否则 2.3 的泄漏无人守）。

---

## ④ 协商

| 项 | 状态 |
|---|---|
| 缺陷是否真实 | ✅ P 探针红证（`EXIT=1`，`got 0, want 1`） |
| 是否为 HEAD 缺陷 | ❌ 不是（HEAD 零匹配，全属未提交改动） |
| 是否阻断验收 | ✅ 是（`rtsc_rdpusb_tests` 红） |
| 归属 | ❌ 不在 E1-E4 任一写域（与 `pending_channels` 同一批作者） |

**待 owner 决策**：指派修复方（与 `pending_channels` 同批作者，或新增授权写域）。
**与 E1 无关**：E1 的写域不含 `rdpusb_client.*`，我在 P1 复核中发现它，仅作为跨域告警。

---

## 我这一轮的教训（第 3 条）

我在同一轮里先报"`pending_channels` 阻塞"，随后发现它已被 01:36 的提交修复；
紧接着又发现同批改动漏实现 `close_failure_count`。
若不跑全量 `rtsc_rdpusb_tests`（只看编译通过），就会漏掉这个"编译通过但断言失败"的缺陷。
**教训 11**：编译绿 ≠ 测试绿。跨域文件只要参与构建，就必须实跑其套件，不能只验编译。
