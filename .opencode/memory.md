# RTSC 记忆（memory.md）

## 项目本质
RTSC = mstsc 逆向重写（Reverse To Source Client）。以 Windows 官方 RDP 客户端
mstsc.exe + mstscax.dll 为逆向对象，用 C++ 跨平台重写，最终支持 Windows 与 Linux。

## 多平台路线（2026-10-23 用户明确指示）

**用户原话**：「先逆向成 C++ 没有问题后我们要考虑 Android/其它平台」
「就是跨平台实现，但先把 Windows 版本搞正确没问题」。

### 顺序（不可颠倒）
1. **先把 Windows 版做正确**（当前阶段）：协议正确性、SChannel 后端、CredSSP、实机连通。
2. **之后**扩 Android / Linux / macOS。**不是现在并行做**。

### 但架构必须从一开始就为跨平台留位（零成本前置）
这些约束**现在就要遵守**，因为事后改造代价远大于当下遵守：

| 约束 | 现状 | 要求 |
|---|---|---|
| 协议层零平台依赖 | ✅ 已满足：`src/proto/*`、`src/crypto/*` 无任何 Windows 头 | 禁止在 proto/crypto 引入平台 API |
| 字节序显式移位 | ✅ 已满足：`byte_order.cpp` 全用 `<<`/`|` 手工拼，无 `htonl`/`__builtin_bswap`/`memcpy` 到整数 | 禁止用平台字节序函数；ARM 大端/小端都必须对 |
| 平台耦合集中隔离 | ✅ 仅 `src/util/crash_guard.cpp` 一处 `#ifdef _WIN32`，且已提供非 Windows no-op | 新平台代码必须新建文件，不得在既有文件里加 `#ifdef` 分支 |
| TLS 后端接口化 | 🔄 `TlsTransport` 纯虚接口已设计（`design-a.md`） | Windows=SChannel，Linux/Android=OpenSSL/BoringSSL，**禁止**把 SChannel 类型泄漏进接口 |
| 测试可跨平台 | ✅ 12 套件全用自研 CHECK 宏，无 gtest/Catch 依赖 | 禁止引入需平台适配的测试框架 |
| CMake 平台分支 | ⚠️ 现为 `if(MSVC)` 加 `/W4 /WX`；`target_link_libraries(rtsc_util PUBLIC dbghelp)` 在 MSVC 内 | 新平台用 `if(CMAKE_CXX_COMPILER_ID MATCHES ...)`，不得假设 MSVC |

### 已知的 Android 特有约束（现在记下，实施时验证）
- **TLS**：Android 系统无 OpenSSL 公开 API，需 BoringSSL（NDK 自带）或自编译 OpenSSL；**不可**假设有 SChannel。
- **证书库**：SChannel 的 `CertCreateSelfSignCertificate`（自签测试用）无对应物，需 BoringSSL 的 `X509` API 或测试期静态证书。
- **字符编码**：Android 全 UTF-8，`wchar_t` 是 4 字节（Windows 是 2 字节）→ **禁止**在协议层用 `wchar_t` 表达 UTF-16；现有 `client_info.cpp` 已有显式 UTF-16LE 编码函数，正确。
- **线程/网络**：Android 用 POSIX socket + pthread；`std::thread` 可用（libc++ 支持）。
- **崩溃取证**：`crash_guard` 的 dbghelp 路径在 Android 需换为 `debuggerd`/`tombstone`，但这是**开发期工具**，不影响产品代码。

### 架构分层目标（最终形态）
```
include/rtsc/proto/   协议编解码（纯数据，零平台依赖）
include/rtsc/crypto/  密码学原语（MD4/MD5/SHA1/HMAC/RC4/NTLM）
include/rtsc/net/     传输抽象：ITransport（socket）、TlsTransport（TLS）
src/net/win/          SChannel 后端 + Winsock ITransport
src/net/posix/        OpenSSL/BoringSSL 后端 + POSIX ITransport
src/net/android/      平台特定（JNI 桥、证书库适配）
```

## 硬约束（用户口径）
- 所有产出物必须位于 F:\rtsc 内；禁止在 C 盘创建/写入任何工作文件（含临时文件）。
  命令行中显式设置 TEMP/TMP 为 F:\rtsc\.tmp。
- 逆向工具链位于 G:\sre（只读使用）：Ghidra 12.1.4、Temurin JDK 21.0.12.1。
- REA 版本以 6.7.0 为准（技能文档中的 6.3.0 已过期）。

## 方法论
1. 双证据源：官方规范（[MS-RDPBCGR] 等）+ 二进制取证（Ghidra/REA）；二者冲突时以
   真实抓包（pktmon）裁决。
2. 分层实现：TPKT → X.224 → MCS(T.125) → 安全层 → 能力交换 → 图形/输入/通道。
3. 每层 TDD：先写规格测试（红）→ 最小实现（绿）→ 重构。
4. 每条协议常量/字段必须能追溯到规范章节或 Evidence 地址。
5. **文本检查与结构检查是两类不同手段，不可互相替代**（2026-10-23 沉淀）：
   - 文本层（doc-lint、残留扫描、正则判据、变异测试）只能发现"字写错了/漏了/不一致"。
   - **控制流结构缺陷（缺回边、变量未定义、状态入口检查与返回点不自洽）会被文本检查全部放过**。
     实例：design-a 的 B1（成功路径无 `continue` → 一次 Receive 只解一条）、
     B2（`extra_len` 从未定义）、B3（`kClosed` 不置 `terminal_` 却承诺幂等），
     三条阻断**全部通过**了 doc-lint(fail=0) + 残留扫描。
   - 伪代码/代码必须**逐路径走查**：列出全部出口与回边，对每个出口断言
     「资源是否已消费」「输出是否已正确累加」「返回值是否符合契约」。
6. **位置类缺陷只能靠执行路径模拟发现**：连续两轮静态审阅都可能放过同一处
   （乙两次读 design-a `plaintext_out.clear()` 都当成"失败路径保护"，
   因为它位置在循环体内才出错）。**"模拟 N 条数据逐迭代走一遍"是唯一可靠手段。**
7. 审计方与被审方**都要能自我更正**：本项目已出现多次"审计 AI 判错后主动撤回"
   （乙撤回 D14、更正绿证 8 机制分析、承认 N5 是自身遗漏），
   以及"主代理判断错误被子代理纠正"（我的"原伪代码也能返回 kOk"分析被乙推翻）。
   **正确性属于团队，不属于角色权威。**

## 改文件与汇报的硬规则（2026-10-23 三次失实后沉淀）

本项目已发生 **3 次「汇报已改但实际未落地」**（`:88` 一次、`kOk_WITH_CLOSED_FLAG` 两次）。
根因两类：①写了替换代码但没跑就汇报；②`assert` 失败被后续串联命令掩盖。
以下 4 条为硬规则，**违反即视为未完成**：

1. **汇报「已改」必须附「改后文件的实际状态」，不是「我写了什么代码」**。
   - ❌「已改为 `re.match(r'^st\b', cond)`」← 这是意图
   - ✅「读回文件：`re.match(r'^st\b'` 命中 :91；`'st' in cond` 仅注释 1 处」← 这是事实
   - 成本 +1 次读回，第 1 类失实归零。

2. **每处替换必须双向断言 + 读回**：
   ```python
   if old not in L[idx]: raise SystemExit(1)      # 锚点失效立即停
   L[idx] = L[idx].replace(old, new)
   # 写完读回
   chk = io.open(p, encoding='utf-8').read()
   assert old_pattern_gone(chk) and new_pattern_present(chk)
   ```
   只检查「旧串在不在」不够，必须检查「替换后旧串是否消失」。

3. **禁止用 `python -c` 串联多个操作**。改文件/验证一律独立脚本文件，
   一次一件事，退出码即结论；PowerShell 侧逐条 `if ($LASTEXITCODE -ne 0) { exit 1 }`。
   **「命令链最后一行成功」≠「每一行都成功」。**

4. **每条正则/锚点检查必须配「等价写法」红证**。
   同一语义至少测三种写法：①行首 `^\s*X` ②`;` 分隔 `; X` ③跨行。
   实例（G8）：`closed_=true; pass`（同行）曾漏检，而伪代码自己就在用 `closed_ = true; return kClosed` 同行写法。
   **锚点是正则最易出错处，且只在特定写法下暴露。**

5. **「变异被检出」≠「检查机制生效」**。
   若变异同时改变了被 EXPECT 比对的动作，报错可能来自上层比对而非下层检查（「顺带检出」）。
   验收新增检查时，必须有**直接调用检查函数**的测试，绕开 evaluate/EXPECT/main。
   实例：`verify_sideeffect_leaf.py` 直接调 `_classify_leaf()`。

6. **门禁文件的缺失必须 FAIL，不能静默 skip**。
   实例（G9）：`verify.ps1` 预检漏了 `$side`/`$csr`，删掉检查器文件后门禁仍通过。
   所有门禁脚本必须先进 `foreach ($f in @(...)) { if (-not (Test-Path $f)) { exit 1 } }`。

## 正则锚点与证据的补充规则（2026-10-23 第 15-16 轮沉淀）

7. **扫描/统计类验证的 12 条铁律**（原 7-29 条压缩；细节见 git 历史）
   a. **先定 oracle 再谈偏差**：任何"多少次/偏多少/是否一致"的统计，必须先写明预言机是什么
      （规范原文/独立参考实现/数学定义/真机抓包）；两个实现互比只能答"是否一致"。
   b. **口径必须全量**：说"全部扫描"就必须覆盖全部候选（含注释、docstring、字符串、跨行），
      并把"扫了多少行/多少个文件"写进输出；只扫子集却宣称全量 = 假证据。
   c. **匹配必须加词/边界**：`x in text` 一律禁止；用 `\b<标识>\b` 或 `<stem>.cpp/.exe`
      等具体展开，否则 `iso` 命中 `poisoned`、`probe` 命中英文单词。
   d. **统计源只取已定性文档**：把"元文档/探针本身的输出"当结论来源 = 自证循环。
   e. **差值要显式写出 A - B = C**，不能只报 A；"22 次匹配"里 20 次是假命中时，
      报"减 20 = 2"才是结论。
   f. **三态判定**：未记录 / 记录且未变 / 记录且改变。把"无记录"折成"未变"= bug 同源。
   g. **状态快照不能覆盖轨迹**：追加式 JSONL 而非覆写 JSON；"记录历史"的工具要检查写入方式。
   h. **before 状态必须在改动前落盘**（`*.before.log` / `*.after.log`），事后补写 = 伪造。
   i. **缺数据要分两类**：环境/工具缺失 → skip 并打印原因；被验证物缺失/无框架/无脚本
       → exit 1（并给显式 override）。把后者当 skip = 静默漏测。
   j. **脚本与日志成对留档**：过程脚本可删，但"结论 + 修复前后输出"必须落到 evidence/。
   k. **禁止硬编码期望值**（如 `code == 8`）：改用"与真实实现比"的对照验证。
   l. **正则扩展后必须反向自测**：既验证"该匹配的都匹配"，也验证"不该匹配的没匹配"。
8. **技术实证记录（TLS/NTLM/CredSSP 等）**：保留在原第 30-146 条（下文），
   核心结论：`dwProtocol` 是 `SP_PROT_*` 位掩码不是 0x0303；`InitializeSecurityContext`
   首次调用必须 `cbBuffer=0, pvBuffer=nullptr` 否则 `SEC_E_INVALID_TOKEN`；
   NTLMv2 的 LMv2 字段与 AV 列表必须按官方文档逐项核对；
   `subprocess` 无法直接 `call vcvars64.bat`（需写 .bat 再 `cmd /c`）。
9. **验证方法论总纲（原 30-146 条压缩；逐条细节见 git 历史）**
   证据优先 / oracle 先行 / 口径全量 / 匹配加边界 / 三态判定 / 快照不覆盖轨迹 /
   缺数据分两类 / 禁止硬编码期望值 / 变异验证 / 同型排查
   —— **与规则 7 的 a-l 同义，以规则 7 为准，不重复展开**。
   规则 7 未覆盖的补充：
   - **双审分工**：一个自顶向下、一个自底向上，避免同向盲区；审计与执行必须不同 AI。
   - **失败即档案**：每次失败记 [尝试][错误][下一步]；同一错误三种方法无解必须升级。
   - **文档与代码同源**：文档里的行号/常量/接口必须可 grep 验证；文档漂移视为缺陷。
   - **注释即契约**：注释写"因为…所以安全"之前必须找到那个"因为"；找不到就不写。
   - **平台差异**：Windows 路径转义、`$LASTEXITCODE` 被循环覆盖、`subprocess` 无法直接 call vcvars
     等平台坑必须实测，不凭记忆。
   - **技术实证（保留结论）**：`dwProtocol` 是 `SP_PROT_*` 位掩码（TLS1.2=0x40）不是 0x0303；
     `InitializeSecurityContext` 首次调用必须 `cbBuffer=0,pvBuffer=nullptr`；
     NTLMv2 的 LMv2 与 AV 列表必须按官方文档逐项核对；
     `SEC_I_CONTINUE_NEEDED` 在不同阶段语义相反；
     `SECBUFFER_EXTRA` 为 0 不代表无数据，需按记录头判断。
## 环境事实
- OS Windows 11 10.0.26200 x64，管理员权限可用
- MSVC 14.44.35207（VS2022 Enterprise），cl/dumpbin/link 在 PATH
- CMake 3.31.6-msvc6 / Ninja 1.12.1 位于 VS CommonExtensions，未在 PATH
- Git 2.55.0、Python 3.14、Node 24.21.0
- 无 IDA / 无 Hopper / 无 jadx / 无 tshark
- 无 OpenSSL、无 vcpkg（加密层必须自带实现，或另行解决依赖）
- 本地 RDP 服务默认关闭（fDenyTSConnections=1）

## REA 接入（2026-10-22 完成）
- `C:\Users\liulilte\.config\opencode\opencode.json` 的 `mcp.rea` 已由
  `rea-agents@6.7.0 setup --client opencode --yes` 写入，手工补 `environment`：
  GHIDRA_INSTALL_DIR=G:\sre\ghidra、JAVA_HOME=G:\sre\java\jdk-21.0.12.1+1、
  TEMP/TMP=F:\rtsc\.tmp、npm_config_cache=F:\rtsc\.tmp\npm-cache、
  REA_GHIDRA_STARTUP_TIMEOUT_MS=1800000，`timeout`=180000。
- 技能 `C:\Users\liulilte\.agents\skills\reverse-engineer-anything` 已升级 v34→v42（207 工具）。
- 独立探针验证：MCP initialize 返回 `{"name":"rea","version":"6.7.0"}`，tools/list 207 项。
- 配置改动需重启 opencode 才在会话内出现 REA 工具；未重启时走 CLI
  `npx -y rea-agents@6.7.0 <cmd>`（同样需上述环境变量）。
- 备份：`.opencode/backups/opencode.json.20261022-141140`、`rea-SKILL.md.20261022-141140`。

## 目标二进制
- C:\Windows\System32\mstsc.exe  10.0.26100.8875  1,114,112 B（仅 shell/连接对话框）
- C:\Windows\System32\mstscax.dll 10.0.26100.8875  9,166,848 B（协议栈核心，ActiveX 客户端）
  sha256 d73c76d65721043cc96484e3483bdd1aab4357a8bfa924465adc572ced0eda05，
  image base 0x180000000，22814 procedures / 20659 strings
- 协议相关模块：rdpbase.dll、rdpcorets.dll、rdpnanoTransport.dll、RdpAvenc.dll、
  rdpcredentialprovider.dll、rdpendp.dll、rdpclip.exe

## 设计原则（E6-E10 沉淀）
- 协议解析一律使用显式偏移 + 边界检查的 Reader，禁止 memcpy 结构体直接映射（对齐/端序风险）。
- 解码函数返回三态：Ok / NeedMoreData / Invalid*，便于流式解析与断链判定。
- 长度字段与实际数据必须一致性校验（TPKT 规范明确要求）。
- 不使用第三方依赖起步（避免 vcpkg/网络依赖），加密层自带实现（已落地）。

## 崩溃取证（2026-10-22 沉淀，用户明确要求）
- **根因**：Windows 未处理异常默认交给 WER，弹出模态对话框 → 进程挂住 → 自动化流水线
  看到的是"超时"而不是"失败"，等于把崩溃信息全部丢掉。只装
  `SetUnhandledExceptionFilter` + `CaptureStackBackTrace` 而没有关 WER、没有 minidump，
  仍然会阻塞。
- **正确做法**（`src/util/crash_guard.cpp`，`rtsc::util::InstallCrashGuard`）：
  1. `SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOGPFAULTERRORBOX|SEM_NOOPENFILEERRORBOX)`
     —— 关掉 GPF 弹窗，这是"不阻塞"的关键。
  2. `_set_error_mode(_OUT_TO_STDERR)` + `_set_abort_behavior(0, _WRITE_ABORT_MSG|_CALL_REPORTFAULT)`
     —— CRT abort 不再进 WER。
  3. `_CrtSetReportMode/_CrtSetReportFile(_CRT_ASSERT|_CRT_ERROR → STDERR)`
     —— assert 对话框改到 stderr。
  4. `SetUnhandledExceptionFilter` + `MiniDumpWriteDump`（ThreadInfo|UnloadedModules|
     ProcessThreadData）+ 文本报告（异常码/地址/模块+偏移/参数/符号化栈）。
  5. `set_terminate` / `_set_purecall_handler` / `_set_invalid_parameter_handler` /
     `signal(SIGABRT)` 全部接管。
  6. 收尾 `TerminateProcess(..., 3)` —— 用非零退出码，让 ctest 立刻判失败。
- **回溯必须最先抓**：`CaptureStackBackTrace` 要在 `CaptureAndDie` 入口调用（`skip+1`），
  否则栈顶全是 crash-guard 自己的帧。
- 输出目录：`RTSC_CRASH_DIR` 环境变量优先，否则 `<exe目录>\crashes`。
- 验证入口：`verify.ps1 -CrashCheck`（三种模式 null/abort/terminate，每个独立目录，
  60s 未退出即判 FAIL，并断言 reason 行与模式匹配）。
- 测试统一入口 `tests/test_main.h` 的 `rtsc::test::run_all(app)`：装 guard + 跑用例 +
  失败时打印 dump 目录，避免每个测试文件重复 main。

## MCS 层事实（2026-10-22 规范核实，推翻早期假设）
- **1002 是 Server Channel（固定 `0x03EA`），不是 I/O 通道、也不是用户通道**。
  客户端**不 join** 1002；它只作为 server→client Send Data Indication 的 `initiator`。
- 客户端 join 顺序（[MS-RDPBCGR] 3.2.5.3.8）：User Channel（Attach User Confirm 分配）→
  I/O Channel（SC_NET 的 `MCSChannelId`）→ Message Channel（仅当非 0）→ Static VC
  （SC_NET 的 `channelIdArray`，顺序与 CS_NET 请求一致）。
- 除 1002 外**所有 channel id 都由服务器指定**，不是规范固定值。
- UserId 编码 = `(id - 1001)` 的 u16 大端；ChannelId 编码 = 原值 u16 大端。
- `DynamicChannelId ::= ChannelId (1001..65535)`；[MS-RDPBCGR] 3.3.1.2 写的
  "1001 to 65536" 与 T.125 冲突，取 T.125。
- Send Data 的 `dataPriority|segmentation|padding` 字节恒为 `0x70`。
  choice 25=`0x64`（请求）、26=`0x68`（指示）。
- Send Data 的 `userData` 上限 **16383**（[MS-RDPBCGR] 2.2 禁止 PER 分片形式）。
- DPU：`21 80` 共 2 字节；[MS-RDPBCGR] 2.2.2.3 写 "mcsDPum (8 bytes)" 是笔误。
- `Result` 枚举 16 值、`Reason` 枚举 5 值；RDP 侧 Result 只用 0 与 14，
  Reason 只用 1（provider-initiated）与 3（user-requested）。
- Fast-Path **不经** TPKT/X.224/MCS，连接建立全程走慢路径。
- GCC 内层长度是 **PER 14-bit determinant**（非 BER），正确上限 `0x3FFF`。
- `h221NonStandard` 是 4 字节 ASCII（"Duca" 客户端 / "McDn" 服务器），前置 1 字节
  PER 长度决定因子（len−4=0）。

## 密码学与许可层事实（2026-10-22 落地）
- 自带实现（`src/crypto/hash.cpp`）：MD4 / MD5 / SHA-1 / HMAC-MD5 / RC4。
  MD4 只为 NTLM 的 NT hash 保留——换成 SHA-* 会直接导致认证失败。
- RC4 是**有状态**流密码：许可的 MAC/加密对、NTLM 的 SEAL 都要求同一实例连续推进。
  用独立实例算 checksum 会得到错误值（已被 [MS-NLMP] 4.2.4.4 向量的红证确认）。
- 许可 L3 密钥派生（[MS-RDPELE] 5.1.2）：
  `SaltedHash(S,I) = MD5(S || SHA1(I || S || ClientRandom || ServerRandom))`，
  `SaltedHash2` 的随机数顺序**相反**（ServerRandom 在前）。这是最易写错的地方。
  `'A'/'BB'/'CCC'` 是字面字符串，不是重复字符。
  `MAC-salt-key` = SessionKeyBlob 前 16 字节；
  `LicensingEncryptionKey` = MD5(后 16 字节 + ClientRandom + ServerRandom)。
- 许可 MAC（5.1.5）= `MD5(mac_salt_key || pad2 || SHA1(mac_salt_key || pad1 ||
  LE32(len) || data))`，pad1 = 40×0x36，pad2 = 48×0x5C，输出**完整 16 字节**
  （不是 Standard RDP Security 的 8 字节截断）。
- `ERROR_ALERT(0x07, 0x02)` = `STATUS_VALID_CLIENT` + `ST_NO_TRANSITION` 是**成功**信号，
  不是失败。当成失败会自己掐断连接。
- `wBlobLen == 0` 时 `blobData` **不出现在线上**（不是"存在但为空"）。
- `EncryptedPlatformChallenge.wBlobType` / `EncryptedHWID.wBlobType` 服务器发垃圾值或
  `0x0001`（官方 dump 即如此），**禁止校验**。
- `NEW_LICENSE_INFO.pbScope` 是 **ANSI**，同结构内 `pbCompanyName`/`pbProductId` 是
  **UTF-16LE**（官方 dump 并存，硬证据）。
- HYBRID_EX 下 L3（许可内部 RC4）**仍然加密**；TLS 只替代 L2（Standard RDP Security），
  只免除 `SEC_LICENSE_ENCRYPT_CS/SC` 标志。
- RSA 是 **raw**（`c = r^e mod n`，无 PKCS#1/OAEP），线上格式 6 字段
  `magic/keylen/bitlen/datalen/pubExp/modulus`，modulus 尾部有 **8 字节零填充**并计入 keylen。
  Windows 实际用 2048-bit（`keylen=264`），规范正文写 512-bit 是过时描述。
- 许可阶段有两条路径：personal terminal server 走**零许可消息**（只解析 16 字节
  ERROR_ALERT）；application server mode 必须走完整 13 步。运行时按 bMsgType 分支，
  禁止编译期写死。

## 安全层事实（2026-10-22 规范核实 + 实机红证）
- **CredSSP 在 TLS 之上**：X.224 CCF（明文）→ TLS 握手 → TSRequest×5（全在 TLS 内）→
  EUAR 4 字节裸 PDU（仅 HYBRID_EX）→ MCS Connect Initial（在 TLS 内）。
- 目标 192.168.1.7:3389 强制 `PROTOCOL_HYBRID_EX`（0x08）：
  `RDP_NEG_RSP flags=0x0F selectedProtocol=0x08`。
- pubKeyAuth v5/6：`SHA256("CredSSP Client-To-Server Binding Hash\0" || nonce ||
  SubjectPublicKey)` 再经 NTLM SEAL 封装成 `LE32(1)||checksum||LE32(0)||ciphertext`，48 字节。
  `SubjectPublicKey` 是证书 SPKI 里的 BIT STRING 去掉 unused-bits 字节，
  **不是**整证书、**不是**整 SPKI、**不是**指纹。
- 本服务器要**裸 NTLM blob**；用 SPNEGO negTokenResp 包会返回 `SEC_E_INVALID_TOKEN`。
- 客户端发 version 1..8，服务器恒回 6。

## TLS / 密码学层结论（2026-10-22 实测，详表见 security-layer.md）

- Windows 侧用 SChannel 实现 RDP 服务器端 TLS 1.2：`protocol=0x0800`、`cipher=0x6610`（TLS_ECDHE_RSA_WITH_AES_256_GCM_SHA384）、`header=13 trailer=16 maxmsg=16384 block=16`，2 轮握手完成。
- CredSSP pubKeyAuth 的 SPKI 由 `CryptEncodeObjectEx(X509_PUBLIC_KEY_INFO)` 得到 294 字节 DER；实际传入用 270 字节（去掉 24 字节 SPKI 头）。把证书直接交给 `CryptDecodeObjectEx` 会 0xC0000005 访问违规。
- SChannel 两个反复踩到的坑：① `DecryptMessage` 的 `sb[0]` 必须显式设为 `SECBUFFER_DATA`+剩余记录，否则返回 0x80090308；② `ISC_REQ_ALLOCATE_MEMORY` 与预分配的 `SecBuffer` 同时用会让 SChannel 替换 `pvBuffer`，导致 0x80090331。
- `SP_PROT_TLS1_2_CLIENT`(0x800)/`SP_PROT_TLS1_2_SERVER`(0x400) 是方向标志不是版本号；版本要用 `SECPKG_ATTR_CONNECTION_INFO.dwProtocol` 校验。
- 双后端策略：Windows=SChannel，Linux=OpenSSL；**禁止**把系统 CredSSP SSP 当作 pubKeyAuth/NTLM 的替代品。
- vcpkg/perl/nasm/OpenSSL 在当前环境全部不可用；不得为了 Linux 后端而在 Windows 侧 fail configure。
- 验证 harness 覆盖 5 项双端检查；不得用自建假接口替代真实检查。
## 教训（2026-10-27）：RAIL/RemoteApp 声明必须按需

- **症状**：客户端连真机 Win11 桌面全黑（服务器发全屏均色黑 tile），mstsc 正常。
- **根因**：客户端无条件广播 `rail` 静态通道 + INFO_RAIL + TS_RAIL_CAPS。Windows 服务器据此准备 RemoteApp 会话，桌面不做合成 → 客户端收到纯黑。
- **规则**：RAIL 三要素（通道广播 / INFO_RAIL / TS_RAIL_CAPS）必须同一开关门控，仅在 RemoteApp 模式开启（mstsc = remoteapplicationmode:i:1）。默认桌面会话禁止声明。
- **方法**：A/B（独立 worktree 构建 HEAD）+ git bisect + 探针（tile 级 non-black 计数）可在 ~1h 内定位此类"服务器按客户端声明改变行为"的回归。
- **附带**：[MS-RDPBCGR] 2.2.11.3 RefreshRect 体 = pad1(1)+count(1)+rects（前导 pad1，写错会触发服务器断开）；GeneralCaps 尾部 refreshRectSupport/suppressOutputSupport 应声明 1。~~highColorDepth=32（24bpp 会话在部分 Win11 构建渲染异常）~~ **已双审裁定为红鲱鱼并废除（2026-10-27）**：24bpp 会话渲染正常（真机 1306328 non-black 实证），当年"24bpp 黑屏"真凶是 RAIL caps 误声明 + fast-path bitmap offset，与色深无关；勿再以"24bpp 部分构建黑屏"为由规避 24bpp。

## 教训（2026-10-27）：线格式必须规范原文+多源交叉验证，禁凭记忆

- 事故：RefreshRect 体按记忆写成 pad1+count（FreeRDP 混淆），SuppressOutput 体虚构 count32+数组；双审以 learn 原文+微软 TestSuites+IronRDP+FreeRDP 四源对照抓出（D-A/D-B），真机观测（刷新 no-op 无重绘）佐证。
- 规则：新 PDU 编解码落地前必须引用规范原文页（learn ID）+至少一个成熟实现（FreeRDP/IronRDP/微软 TestSuites）交叉核对字段序；测试用规范字节写（断言需求不锁定实现）；真机回归观测（colours/rendered 跳变）作为最终验收。
- 流程有效：双审（甲客户端/乙服务器+交叉磋商+三方证据）在 51/51 全绿的情况下仍抓出 2 个高危线格式缺陷——测试绿≠线格式对。
- 32bpp 注意（2026-10-27 已修复）：RDP6 planar 解码 N1-N7 缺陷（逐扫描线模型/段首 run/CD 头路由）已按 FreeRDP planar.c oracle 修复并经真机 32bpp 会话回归；24bpp 全链已实证。


## 教训（2026-10-28）：位图解码必须断言行序方向

- 32bpp planar 修复后桌面整体垂直镜像：像素算术被双审+预言机验证，但行序（bottom-up vs top-down）三方都漏了——真机向量解码值全对、方向反。
- 规则：位图类编解码测试必须包含垂直不对称内容断言（首流行 vs 末流行颜色不同），并引用调用方 vFlip 语义（FreeRDP bitmap.c 对位图更新传 vFlip=TRUE；planar.c vFlip 分支 beg=height-1 递减）。

## 环境（2026-10-28）：cmake/ctest 绝对路径
- cmake 不在 PATH。统一用：C:\Program Files\Microsoft Visual Studio\2022\Enterprise\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe（ctest.exe 同目录）。
- 子代理若报 cmake 找不到，直接用该绝对路径，不要花轮次排查 PATH。

## 【最高纪律·2026-10-28 用户裁定】本项目是逆向工程：禁止 AI 自行编造，必须对齐反汇编证据

**用户原话**：「本工程最顶级纪律这是逆向工程，禁止AI自己乱编，必须对齐反汇编证据。」

### 规则（高于一般工程习惯；违反则该批次作废并回溯已合并内容）
1. **任何关于微软行为的论断必须附二进制证据**：`模块!函数名` + 地址 + 伪代码/汇编片段（或 `亿evidence_id`），或 pktmon/Wireshark 抓包字节。三者皆无 → 不得写进代码、注释、测试期望、提交信息、报告。
2. **规范只是下限**：`[MS-RDPBCGR]`/`[MS-RDPECLIP]` 等规定「必须如何」；「微软实际选了什么」（滤波器、常量、默认值、顺序、降级路径、边界）只能来自二进制。二者冲突以二进制为准，并在注释中同时标注两者。
3. **测试期望禁止由生产实现反推**：期望只可来自 ①二进制取证 ②规范原文 ③真机抓包/真机截图 ④独立参考实现（不得调用被测代码）。「先改实现再重钉期望」＝造假。
4. **注释中的「mstsc 是 X」必须附地址**；无证据者删除或标 `UNVERIFIED:`。
5. **每批对齐必须产出证据文档** `docs/spec/<area>-evidence.md`：问题 / 证据（地址+片段）/ 结论（与推断分开）/ 对应实现位置 / 验证方式 / 变异反证方案。
6. **不得用「成熟实现（FreeRDP/IronRDP）」替代 mstsc 证据**：它们可作为交叉参考，但不得作为「微软行为」的唯一依据。

### 已发生的 4 次乱编事故（永久反例）
- planar 行序：凭 FreeRDP 记忆推断，未对齐 mstsc → 活机整屏垂直镜像。
- cliprdr 方向：凭错误记忆让客户端发 Monitor Ready，违反 [MS-RDPECLIP] 2.2.2.2（Server Monitor Ready）。
- drdynvc 裸 DATA：审计与实现都判「无 DATA_FIRST 的 DATA 丢弃」为合规，违反 [MS-RDPEDYC] 3.1.5.2.2。
- 缩放插值：`src/client/view.cpp:144-148` 注释断言「Bilinear ... is what mstsc does」；二进制证明是 `SetStretchBltMode(hdc,4)`=HALFTONE（`FUN_18003444c`）。

### 已取证事实（可直接引用，勿再猜）
- mstscax.dll sha256 前缀 `d73c76d65721043c`，PDB `mstscax.pdb`。
- 缩放：`FUN_18003444c` `SetStretchBltMode(hdc,4)`(HALFTONE) + `SetBrushOrgEx(0,0)`；仅 x/y 比例均 1.0f 走 `BitBlt(0xcc0020)`，否则 `StretchBlt(0xcc0020)`；属性 `EnableSmartSizing`/`ZoomLevel`(100)。佐证 `FUN_180191d30`、`FUN_1804cfb98`。
- 输入：`FUN_1801185e0` 用 `MapVirtualKeyW(vk, MAPVK_VK_TO_VSC)` 取扫描码并由 `FUN_1800e8dfc(inst,0x100/0x101,vk,sc)` 合成键消息；右 Win 置 `|0x8100`；焦点变化时重放 Shift/Win 归位并清零 `+0x414/+0x418`；本地 `keybd_event` 一律带 `dwExtraInfo=0x4321DCBA`；`FUN_180118940` 用 `0x414/0x418` 跟踪 LWIN/RWIN 按下态。
- 调用点分布：keybd_event 10 / SendInput 4 / SetCursorPos 7 / MapVirtualKeyW 126。

## 教训（2026-10-28）：计数必须后置、收尾必须必达、稳定性必须多次采样
- **计数后置**：`++live`／`++count` 之类别在资源创建（`std::thread`、socket、句柄）**之前**递增；创建失败时无人递减 → 等待方永久阻塞。要么后置，要么作用域守卫回滚 + notify。
- **收尾必达**：detached 线程的「减计数 + notify_all」若放在 try 之外，异常即 `std::terminate` 杀全进程或永久挂起。收尾必须 noexcept（内部 try/catch 兜底）。
- **稳定性采样**：单次全绿 ≠ 稳定。零余量断言（期望 == 理论上限）在 Windows 定时器粒度（~15.6ms）下约 15% 概率失败。门禁判定要求：断言留 ≥2× 余量 + 多次运行给分布。
- **交叉验证价值**：两位审计用各自探针独立命中同一缺陷（R-A）与同一抖动（D-1），比单方报告可信度高一档；但也说明「单方全绿」可能是运气。

## 教训（2026-10-28）：审计分歧必须由**自建独立探针**定案，不得择一采信
- 甲与乙在「整数比降采样是否平均」上结论相反，各自都带探针数据。父代理未择一采信，而是**自写最小 GDI 探针**（`arb.cpp`，30 行）复现：结果与乙一致。
- 规则：①两审计结论冲突时，**不得按权威/字数/置信度选择**，必须由第三方（父代理）用最小可复现实验定案；②定案后必须同时纠正**错方的书面材料**（甲工单里的 D4 措辞），否则错误会随文档继续传播；③探针与本仓库代码隔离（`%TEMP%`），避免"用被测实现验证自己"。
- 附带确认：GDI HALFTONE 的降采样是**近似 box**（`probe_q3`：GDI vs 精确 box `mean|d|=1.00`，而抽点实现 `mean|d|=8.00`），放大是精确块复制。契约据此区分「与 mstsc 一致」与「有意改进」。

## 教训（2026-10-28）：索引公式必须用能区分候选的输入实测，不能用"看起来对"的样例
- 我（父代理）此前凭「2x/1.5x 与 floor 逐字节吻合」就指示用 `floor(d*S/D)`，但该公式在 `3→5`（失配 9/25）与 `8→13`（失配 3/13）上错整列。
- 正确做法：**构造能区分候选公式的输入**（非整除比例、源尺寸与目标尺寸互质），并用"源像素值=源索引"的图直接读出映射，再逐组统计失配数。
- 公式：`src = ((2*dst+1)*SrcSize - 1) / (2*DstSize)`（半像素中心 + 整数除法，平局向下），对整数倍自然退化为块复制。
- 同类教训：`2x/1.5x 恰好吻合`不足以证明公式正确——整除比例会掩盖取整差异。

## 教训（2026-10-28）：并发跑测试会伪造出"随机失败"，先排环境再谈缺陷
- 同一份代码：并发时 20 次挂 7 次；独占时 6 次 0 失败、另 12 次 0 失败。差异**完全来自端口争用**（测试用硬编码端口 3390-3398/3480-3488）。
- 规则：①稳定性结论必须注明"独占运行"；②发现"随机失败"先查：残留进程、端口占用、并发测试、共享构建目录；③测试宁可用运行时分配端口，也不要硬编码。
- 推论：此前多位审计报告的"15% 抖动"（`inputs >= 10`）也需重新审视——零余量断言是真实缺陷，但**实测失败率**可能被并发污染放大或缩小。

## 教训（2026-10-28）：计数递减必须"恰好一次"且与可抛操作解耦
- 事故形态：`--live` 在两条路径上都可能执行（body 收尾 + launcher 失败回滚）→ `size_t` 下溢成 SIZE_MAX → `cv.wait(live==0)` 永久阻塞。审计红证：`live=18446744073709551615 HUNG=1`。
- 根因：回滚条件（`started==false`）**不能证明 body 没跑**——launcher 完全可能先启动 body 再失败/抛异常。
- 正确做法：**计数交接原子化** `if (counted->exchange(false)) { --live; notify_all(); }`，让"哪一方负责扣减"由原子交换决定，而不是由启动方的返回值推断。
- 同型：`--live` 与 `erase`（可抛）放同一个 try，一旦 erase 抛出，`--live` 被整段跳过 → 同样卡死。**递减必须独立于可抛操作**（scope guard 或独立临界区）。
- 推论：凡"资源计数 + 等待方"结构，都要问两个问题：①每条退出路径是否恰好递减一次？②递减是否可能被异常跳过？

70. **量纲/单位必须锚定外部权威；内部往返自洽不构成验证**（第 792 轮，同型家族第 12 例）。
    本仓滚轮：encoder 与 decoder 用同一个错误单位假设（格当单位、magnitude+负号标志），
    往返测试永远绿，而真实对端（mstsc）读到的是 1/120 格——**单位错误不会在自证中暴露**。
    正确单位来自三份外部权威（FreeRDP PR #6806 / Remmina 4a546fac / gnome-remote-desktop f134b16）+ [MS-RDPBCGR]。
    **判据：任何"数量/单位/量纲"契约，必须先给外部权威来源（规范/成熟实现），再写断言；
    断言的期望值禁止取自本仓实现的输出。**
    同族：encode→decode 自证、测试固化缺陷（"那个字节今天解得对"不等于规范解得对：
    `0x0301` 在旧实现= -257，在正确实现= -255，断言必须锚规范位布局）。
71. **位/字段定义只能查规范原文表格，不能靠"命名空间"推断**（第 797 轮，本仓第 16 例）。
    我曾裁决"`TS_FP_RELPOINTER_EVENT.flags` 属 PTRFLAGS 命名空间，故不存在 PTRXFLAGS_BUTTON1/2"，
    据此删掉相对事件的 X1/X2 解码。官方原文实际是：
    「The possible flags are **identical** to those found in the pointerFlags field of the
    TS_RELPOINTER_EVENT structure」，而该表**同时**列出 PTRFLAGS_* 与 PTRXFLAGS_BUTTON1(0x0001)/BUTTON2(0x0002)。
    **同一 16 位字段的不同位段并不互斥**——"命名空间"是我发明的概念，规范里没有。
    **判据：①任何位定义裁决必须 webfetch 规范表格并逐位抄行；②审计的"语义矛盾"若不能在原文逐行指出，
    只能记 UNVERIFIED 并保留原行为，禁止据此改代码；③裁决比报告更危险——报告错了会被复核，
    裁决错了会被执行并提交。**

72. **豁免/旁路必须由有界状态集合定界，禁止按事件类别豁免**（第 807-811 轮，本仓输入注入）。
    事故形态：为了让"键抬起不丢"，我下令 `if (is_release) accept;`——**按事件类别**绕过硬上限 1024。
    结果单条 32KB PDU 可带 ~16k keyup 全入队（外加每事件 O(N) 扫描 → O(N²)）。
    正确形态：豁免条件必须是**有限集合的成员判定**（`pressed` 中仍持有该键/按钮），而非类型谓词。
    **判据：任何 `if (X) 绕过容量/限流/配额` 的 X 若不引用有界状态，即为无界入口；
    必须写出上界公式并构造"远超上界"的输入测试。**
    附带：写进文档的不变式必须区分**峰值**与**瞬时**（本仓瞬时公式被探针违反 774 次，
    峰值 `hard + 515·K` 才成立）——否则下一个人会按错误公式做断言并"发现"假缺陷。

73. **幂等哨兵 + 可抛调用 = 永久损坏**（第 819 轮，本仓 `ReleaseInput`）。
    模式：`if (done) return; done = true; <可抛调用>; <真正的清理>`。一旦可抛调用抛出，
    `done` 已为真，清理**永不再执行**——本仓表现为租约槽永久泄漏，此后所有会话被拒。
    **判据：①列出函数内每个可抛调用；②检查"哨兵置位"是否早于"清理完成"；
    ③若有，清理必须 `try/catch` 包住且无条件执行（或把清理提到哨兵之前）。**
    方法论：**读码对异常路径系统性失明**——我连续 5 轮逐行核对了这段代码、两次审计也放行，
    抓到缺陷的审计只是多做了一个"让 sink 抛异常"的测试替身。凡涉及资源释放/幂等守卫，
    必须构造注入异常（throwing stub）的测试，而不是靠肉眼"看顺序对不对"。
74. **验收只钉"0 failing + 用例名"，禁止钉 checks 总数**（第 832 轮，本仓 `rtsc_server_tests`）。
    同一份代码连跑，checks 数在 561/562/563/565/566/574 之间浮动——因为部分用例在 `WaitUntil`
    循环内做 `CHECK`，轮次由调度决定。把 checks 数写进验收判据，会让"绿"变成碰运气，
    并诱使下一个人去"修"一个不存在的回归。
    **判据：验收门禁 = `0 failing tests` + 指定用例名逐条 OK；checks/tests 总数只作参考，不作契约。**
    更一般的规则：**凡是"由调度决定次数"的断言，都不该进总数契约**（重试轮询、并发收敛、时限探测）。

75. **"序列类"缺陷的正确修法要覆盖同序列中未打标记的部分**（第 829 轮，本仓 PAUSE）。
    PAUSE 的线上序列 `04 1D / 00 45 / 05 1D / 01 45` 里只有两个 CTRL 带 `0xE1` 标记；
    只丢"带标记的事件"会留下 `0x45` down/up，NumLock 照样被切换。
    **判据：修完必须用序列编码器的完整输出（本仓 `EncodePauseKey()`）端到端断言，
    并要求"误杀"方向也有用例**（本仓：独立 NumLock tap 必须产出 2 个动作，
    否则"全局丢弃 0x45"这种假修复能全绿通过）。
    状态机设计要点：窗口必须有**上界**（本仓"孤立 E1 最多吞一次 NumLock tap"），
    否则一个孤立的起始标记会永久吞掉后续所有同类事件。
## 历史沉淀·方法判据（2026-11-02..11-06 合并，2026-11-17 裁剪）

> 本块由 50 条逐批教训合并而来，只保留仍有效的判据；原文备份见 `.opencode/backups/memtrim-20261117-182818/memory.md`。

1. **变异体必须先 `BUILD_EXIT==0` 才算数**。`/WX` 下 `if (false && cond)` 触发 C4127、删变量触发 C4100/C4505，得到的是编译失败而非红证——跑的是旧二进制，会报 0 failing。判定顺序固定：先构建成功，再看测试红。
2. **变异矩阵禁止累积应用**。每个变异前从干净基线恢复 + 断言替换命中次数==1 + 反向 grep 确认变异串 0 命中，再编译再跑。累积应用会让后一个变异跑在前一个的旧二进制上。
3. **边界断言必须成对**。每个 `<= max` 判断要有「max 接受 + max+1 拒绝」；每个 `>= min` 要有「min 接受 + min-1 拒绝」。只测拒绝会放过过严实现（把 65535 收紧到 65534 仍全绿）。
4. **同一输入的多条编码路径必须同终态**（D2 双路分叉）。raw UTF-8 与 JSON `\uXXXX` 是同一字符串的两条路径；转义解码必须覆盖八种标准转义 + `\uXXXX`，代理对要断言高/低两端都出现且顺序正确。
5. **纯计数证明不了"发的是正确的那 N 次"**。只要被测输出是动作序列，就必须有观测**内容与顺序**的 seam；`injected=N` 这种计数器在合并/排序/时序全改坏时照样全绿。
6. **纯查询函数禁止自己取时钟**。`MoveDue` 内部再采 `Clock::now()` 会与调用方已采的 `now` 比较，语义退化为"两次采样恰好相等"。时间点必须由调用方传入。
7. **"修对了" ≠ "有回归网"**。若缺陷只影响延迟/资源而不影响可观测输出，必须登记 known gap 并说明为何不能加断言（跨负载不稳定），禁止为让变异变红而写依赖时序的假测试，也禁止声称"已完全覆盖"。
8. **"文件是否被 git 跟踪"只能自己查**。`git ls-files --others` 对含 `%`/`(`/`,` 的路径会转义而漏报；可信口径只有 `git cat-file -s HEAD:<path>`、`git log --diff-filter=A`、`git status` 状态码。
9. **提交前检查暂存区**。`git add -A` 会把 `.opencode/` 下的流程记录一并暂存；代码提交与流程记录必须分离。
10. **状态机单测证明不了"进得来"**。跨层功能必须同时有 ①状态机分支测试（进来之后正确）②路由/集成测试（能进来）。选择测试层要看行为归属：状态机行为在状态机测，传输行为在 Client 测。
11. **单监听器是隐藏容量上限**。`listener_` 单值会让第二个动态通道顶掉第一个；改成 vector + 去重 Add + Remove + 广播后，还要专门写"两个都收到/重复 Add 不重复投递/Remove 后一个停一个继续"三类用例。
12. **写入的协议状态必须有读取方**。`error_info` 解析后无人读取会让服务器给出的断开原因被通用错误覆盖；新增字段时普查 getter 消费者。
13. **同一策略必须抽成单一判定函数**。Win 键策略同时存在于消息循环与翻译层，只改一层会被另一层静默抵消。
14. **缩小的窗口 ≠ 关闭的窗口**。守卫把"无限"缩到"每次迭代至多一个"时，文档与提交消息必须写"窗口缩小 + 诚实登记为未修"，不得写"已修"。

## 历史沉淀·协议字段事实（2026-11-02..11-06 合并）

- **请求 32bpp**：TS_UD_CS_CORE 中 `highColorDepth=24` + `RNS_UD_CS_WANT_32BPP_SESSION(0x0002)` + `supportedColorDepths=0x0009`（24|32）。15→0x0004、16→0x0002、24→0x0001；4/8 无对应位。
- **DISP MONITOR_LAYOUT 40 字节布局**：Flags(16) Left(20) Top(24) Width(28) Height(32) PhysicalW(36) PhysicalH(40) Orientation(44) DesktopScale(48) DeviceScale(52)；monitor 起始 16 = 8 头 + MonitorLayoutSize(4) + NumMonitors(4)。NumMonitors 在 12。
- **DISP CAPS**：Length 含 8 字节头，PDU 固定 20 字节；layout 的 Length = 8 头 + 8 固定 + 40*N。
- **DISP 字段分 ignore / reject**：PhysicalWidth/Height、Orientation 超范围时服务器忽略；Width/Height 范围、overlap、adjacency 是 reject（发送前必须校验）。
- **DISP 边界取整**：`8193` 先取整到偶数 `8192` 再校验，是合法值；断言必须表达归一化后的结果。
- **mstsc `/admin`**：`TS_UD_CS_CLUSTER` Flags = `REDIRECTED_SESSIONID_FIELD_VALID(0x00000002)`，RedirectedSessionID = 0。
- **Save Session Info**：`TS_LOGON_INFO_VERSION_2::Size` 官方 0x12=18（固定部分），FreeRDP 另接受 576（服务器上报整体大小），两者都要接受；`TS_LOGON_INFO_EXTENDED::Length` 含自身 = 2 + FieldsPresent(4) + 字段块 = 38。
- **ARC cookie**：`ARC_SC_PRIVATE_PACKET` cbLen=28、16 字节随机数必须来自 `crypto::RandomBytes`；`ARC_CS_PRIVATE_PACKET` 链尾长度必须恰好 28，否则整段不发。链式约束：构造时必须前置 `has_session_id` 与 `has_performance_flags`，否则 `arc_cb` 为 0、cookie 不被解析。
- **插入新 PDU 会破坏脚本化读序**：依赖"active 后第一个 PDU"的测试必须消费并断言新 PDU 再继续。
## 教训（2026-11-07）：重连调度器与证据纪律
## 教训归档:2026-11-07 批量条目(36 条) → 已折叠

原始全文(W8 裁剪前 451 行)备份:.opencode/backups/memory.md.20261122_164201。
折叠理由:36 条均为同一时期的实现细节复盘,核心规律已在上文「历史协议字段实证」「校验与证据纪律」两节归纳;保留下列可检索索引,避免全文堆积(E6-E10)。

| 主题 | 关键结论(可直接复用) |
|---|---|
| 接口/证据纪律 | 只信工具实测与仓内行号,不凭记忆下结论;无证据必须标未验证 |
| 通道未打通状态判定 | 先证「通道 ready」再证「协议未实现」,两者混淆会误判 |
| rail/rdpusb 字段边界 | 变长字段必须在 encode/parse 两侧对称校验长度上限 |
| 设备枚举映射 | 枚举顺序与 idx 必须单一权威来源,双源即错位 |
| Win32 消息语义 | WM_* 的 lParam 高位需符号扩展检查,直接取 LOWORD 会丢负数 |
| 位图格式/BMP 头 | 行序(top-down vs bottom-up)、stride 对齐、alpha 预乘三处最易错 |
| rdpusb NoAck / IO_CONTROL | 无响应路径必须有超时与状态复位,否则挂死 |
| URB 合成 | 固定头 + 变长 body 必须分别计长,不可复用同一长度字段 |
| [MS-RDPESC] IOCTL | 输出缓冲长度必须上限保护(防 4GiB 分配) |
| GetStatusChange 超时 | 定时器必须与取消成对,否则泄漏 |
| 异步 IOCTL / 异步执行 | 完成后必须回写状态并唤醒等待方,双路通知只采纳一次 |
| GUI 异步命令 | 命令队列必须有 in-flight 单元,防重复消费 |
| DR_DEVICELIST_REMOVE | 移除必须清理关联表,只删条目会留悬垂引用 |
| .rdp 文件解析 | 未知键忽略、已知键校验;优先级 命令行 > .rdp > 默认 |
| .rdp 动态通道/驱动重定向 | drivestoredirect 与 drdynvc 互相独立,不可推断 |
| GUI 菜单/状态栏 | 菜单项启用态必须与真实状态同步,否则点了无效 |
| 密码凭据 | 密码只在内存传递,不落盘不打印 |
| rdpdr 卷/文件信息 | Volume/Attribute/Device 三类结构字段位置不同,不可互套 |
| rdpdr SET/QUERY_INFORMATION | 目录 minor 字符必须与请求类型匹配 |
| rdpdr LOCK_CONTROL / SET_VOLUME_INFORMATION | 未实现项必须显式拒绝而非静默成功 |
| 剪贴板重定向一般 | 格式协商与数据分片必须成对,跨通道 ID 不可混用 |
| Win32 窗口后端 | 线程亲和:窗口操作只能在创建线程 |
| redirectcomports | 串口重定向需独占声明,失败必须回报 |
| 打印机重定向 | FileId 必须单调且与设备表对应 |
| drdynvc 服务端通道 | 通道创建/关闭必须与客户端成对(W3 备份) |

## [数据丢失标记] 批194-366 记忆条目（2026-11-12 批382 审计）
- 本区间内容在批379 编码事故（PowerShell GetEncoding(936) 写 UTF-8 文件）中被毁为不可逆乱码：
  3465 个字面 ? 占位=原始字节永久丢失，936 逆向实测 cjk_gain 全负（FFD 暴涨）无法恢复。
  该区间既不在 git HEAD（止于批193）也不在工作树可恢复段（批367-381），故整体丢弃，仅留此标记。
- 备份：.opencode/backups/batch382-memory-corruption-audit/（含损坏快照与严格审计数据）。


- H.264 位级测试向量（2026-11-11 批367-369）：IdrSlice()/IdrSliceWithDc() 按位紧打包，Nal() 已预置 0x65 NAL header，IdrSlice 只含 slice header payload（不重复 0x65）。slice header 字段：first_mb_in_slice ue(0) / slice_type ue(7)=I / pps_id ue(0) / frame_num(4) / idr_pic_id ue(0) / pic_order_cnt_lsb(4) / slice_qp_delta se(0) / disable_deblocking_filter_idc ue(1)=skip alpha beta；宏块 mb_type ue(2)=2 / i16mode ue(2)=3 / cbp ue(0) / cmode ue(0)。H264BitReader MSB-first，GetBit 位溢出返回 false，GetBits 位溢出返回 0（[READ:F:\rtsc\src\proto\h264.cpp:30-35,61-66]）。
- DecodeH264Frame 必须在 Yuv420ToRgba 之前执行 out.rgba.resize（[READ:F:\rtsc\src\proto\h264.cpp:483-485]），否则 rgba.data() 为 nullptr，Yuv420ToRgba 提前返回，is_idr 未置位。
- 变异 M114（mb_type !=2→==2）caught 后恢复全绿；M115+ 留待完整 64x64 I 帧系数重建。

- 变异测试 M115-M116（2026-11-11 批370）：M115 IntraPred16x16Block DC case（放弃顶边累加）→ caught；M116 InvTran4x4 缩放（>>2→>>1）→ caught；恢复后全绿；
- M114 为假变异（系数被 int16_t 截断为 0，不可见），保留为注释标记，不构成有效验证（[READ:F:\rtsc\src\proto\h264.cpp:523-531]）。
- 系数重建路径单元测试：h264_intra_pred_16x16_dc_block（IntraPred16x16Block mode 2 DC），22 测试 / 130 检查全绿。


- 变异测试 M117（2026-11-11 批371）：CavlcDecodeCoeffs sign 分支互换（sign ? level : -level）→ caught（h264_cavlc_decode_coeffs_single_level 红），恢复后全绿；
- CAVLC 单系数测试向量 0x54（total_zeros=1, level=+1, sign bit=0）；
- 系数重建路径单元测试现有：h264_cavlc_decode_coeffs_eob（EOB 全零）、h264_cavlc_decode_coeffs_single_level（单系数）、h264_inv_tran_4x4、h264_intra_pred_4x4_dc、h264_intra_pred_16x16_dc_block、h264_yuv420_to_rgba。


- 变异测试 M118（2026-11-11 批372）：out.is_idr 取反 → caught（3 个 IDR 用例红），恢复后全绿；
- M119（rgba.resize 缺 *4）→ 崩溃非干净失败，恢复；M119（width/height 互换）→ 64x64 不可见，恢复；
- M114（dequant shift）→ 保留为注释标记（假变异，系数被截断）。
- 系数重建路径单元测试现有 5 条：eob/single_level/inv_tran/intra_pred_4x4/intra_pred_16x16_dc/yuv420_to_rgba。



## 归档说明

批 373 - 批 499 的逐批记忆条目已于批560 收尾的 W8 裁剪（共 452 行）。
原始全文备份：.opencode/backups/memtrim-20261117-152656/memory.md。
保留口径：上方结构/原则段不裁剪；批500 起全部条目保留。

## 批500 真机协议路径取证（2026-11-16）

- **GDI 路径干净**：目标服务器只发 primary MemBlt(0x0D) + secondary CacheBitmapCompressedRev2(0x05)。无 unsupported、无 skipped、无 parse fail。
- **RAIL 路径干净**：服务器发 HandshakeEx(0x0013) + Sysparam(0x0003)×2，全部处理；无 window move / exec result（服务器策略）。
- **RDPGFX/DVC 未启用**：drdynvc ready=0，该会话走纯 GDI。
- **无新缺口**：本轮为纯取证，未改代码（DIAG 已还原）。C0 双配置 + ctest 91/91×2。

## 批501 H264 SPS 字段丢弃缺陷（2026-11-16）

- **根因**：`ParseH264Sps` 对 `log2_max_frame_num_minus4` / `log2_max_pic_order_cnt_lsb_minus4` 调用 `(void)bits.ReadUe()`，字段从未存入 `H264Sps`；但 `ParseSliceHeader`/`ParseSliceHeaderBits` 用它们计算 bit 数（默认 0 → 恒 4 bit）。服务器 SPS 声明非 0 时切片头解析错位。
- **修复**：两处改为 `out.log2_max_frame_num_minus4 = bits.ReadUe();` / `out.log2_max_pic_order_cnt_lsb_minus4 = bits.ReadUe();`。
- **测试**：新增 `h264_sps_preserves_log2_frame_num_and_poc_lsb`（log2_fn=4, log2_poc=2）。
- **变异 RED→GREEN**：改回 `(void)` → `got 4, want 6` FAIL；恢复 → GREEN。
- **教训**：读取后丢弃的字段若被下游使用，必须存储；测试必须覆盖非默认值。

## 批502 H264/图解码器全量字段审计（2026-11-16）

- **H264 PPS/SPS/slice header**：所有下游使用字段均已存储，无 `(void)` 丢弃；批501 的 log2 字段是唯一的字段丢弃缺陷。
- **ScaleSurfaceClipped 上界**：kMaxZoom=5 × max src 8192 = 40960 无 int 溢出；x1/y1 用 min(dst.width, vt.x+vt.width) 钳制，无 OOB。
- **RFX progressive prog_bit_pos**：4-bit nibble（0..15），shift 最大 15，uint8_t/int32 运算无越界。
- **其他解码器（bitmap/nsc/rfx/rfx_progressive）**：无 `(void)` 字段丢弃。
- 本轮为纯审计，无代码改动。C0 双配置 + ctest 91/91×2。

## 批502b H264 切片头端到端测试（2026-11-16）

- **缺陷**：批501 的 SPS 字段测试只证明 struct 值正确，未证明 `ParseSliceHeader` 真的用这些宽度。若实现改用固定 4-bit 而 SPS 字段仍存对，原测试仍绿。
- **修复**：新增 `h264_slice_header_uses_non_default_log2_widths`——构造 log2_fn=4/log2_poc=2 的 SPS + frame_num=0xA5(8bit)/poc_lsb=0x2A(6bit) 的 slice，断言解析出 0xA5/0x2A。
- **变异 RED→GREEN**：强制 `frame_num_bits=4`/`poc_lsb=4` → `got 10, want 165` / `got 14, want 42` FAIL；恢复 → GREEN。
- **教训**：字段存储正确 ≠ 下游使用正确；必须端到端验证「值→解析结果」链路。

## 批503 H264 log2 字段范围校验（2026-11-16）

- **缺陷**：`ParseH264Sps` 对 `log2_max_frame_num_minus4`/`log2_max_pic_order_cnt_lsb_minus4` 无上限校验。`ReadUe()` 可返回 0xFFFFFFFE，`+4` 后 uint32_t 溢出回绕为 2 → 切片头 bit 数错误、解析错位。
- **修复**：两处加 `if (... > 12) return Status::InvalidField;`（[ITU-T H.264] 7.4.2.1 规定 0..12）。
- **测试**：新增 `h264_sps_rejects_log2_fields_above_spec_range`（ue(13) 两个变体）。
- **变异 RED→GREEN**：移除范围检查 → `ParseH264Sps(...) == InvalidField` FAIL；恢复 → GREEN。
- **教训**：解码器审计必须覆盖字段取值域，不止存在性；Exp-Golomb 字段的溢出风险在算术使用前必须校验。

## 批504 H264 PPS FMO 拒绝（2026-11-16）

- **缺陷**：`ParseH264Pps` 对 `num_slice_groups_minus1` 无校验。>0 选择 FMO，切片头含 slice-group 字段；本解码器不读这些字段 → 静默错位。
- **修复**：加 `if (out.num_slice_groups_minus1 != 0) return Status::InvalidField;`。
- **测试**：新增 `h264_pps_rejects_flexible_macroblock_ordering`（ue(1) 变体 + 单组 PPS 仍通过）。
- **变异 RED→GREEN**：移除检查 → `ParseH264Pps(...) == InvalidField` FAIL；恢复 → GREEN。
- **审计结论**：SPS/PPS 其余 ReadUe 字段（seq_parameter_set_id/bit_depth/frame_crop/max_num_ref_frames/weighted_bipred_idc/ref_idx）均无数组索引或算术使用，无溢出风险；crop offsets 的 `*crop_unit` 最大和 0xFFFFFFF8 恒 >= w，被 `>= w/h` 拒绝，安全。

## 批505 drdynvc 全局缓冲上限入口缺口（2026-11-16）

- **缺陷**：`DynvcReassembler::Feed` 的 `kMaxBufferedBytes` 检查只在 `kData` 分支存在，`kDataFirst` 分支完全缺失。单个 DATA_FIRST 可携带至多 `kMaxMessageLength`(=16MB) 字节，而 `kMaxBufferedBytes == kMaxMessageLength`，因此一个大的首分片加上任何其他挂起通道即突破上限而不被拦截。
- **次生缺陷**：溢出路径 erase state 但只返回 `false`（「未完成」），调用方无法区分「正常缓冲」与「协议错误」，后续分片被当作独立消息投递（静默错位）。
- **修复**：(1) `Feed` 增 `bool* overflowed = nullptr` 出参；(2) DATA_FIRST 分支补 `buffered_bytes_ > kMaxBufferedBytes` 检查并置标志；(3) `drdynvc_client.cpp` 三处调用点按标志计 `reassembly_fail_count_` 并 `ResetAll()`。
- **测试**：新增 `dynvc_buffer_overflow_raises_flag`（两通道各 9MiB/16MiB → 18MiB > 16MiB 触发）。
- **变异 RED→GREEN**：移除 DATA_FIRST 上限检查 → `buffered_bytes() == chunk (got 18874368, want 9437184)` FAIL；恢复 → GREEN。
- **教训**：资源上限必须在**所有**进入累积的入口强制，不能只在续充分支；溢出分支必须给出可观察信号，否则调用方继续喂数据导致协议错位。

## 批506 reassembler 同型缺陷排查（2026-11-16）

- **触发**：批505 修复 drdynvc「上限只在续充分支强制 + 溢出不可观察」后，按 C7-C9 排查全部同型实现。
- **ChannelReassembler（cliprdr/rdpdr/rdpsnd/rail 共享）**：单通道单消息（`started_`），FIRST 入口即检查 `header.length > kMaxChannelMessageBytes`；累计用减法防溢出（`buffer_.size() > cap - size`）。**无同型缺陷**。
- **RdpdrControlReq::parse**：`input_buffer_length > r.remaining()` 拒绝；`output_buffer_length` 虽未校验但下游仅用于 `encoded.size() > output_limit` 比较，无分配/拷贝/索引。**无内存风险**。
- **环境性抖动**：`desktop_gdi_pixel_matches_getpixel` 采样真实屏幕与 GetPixel 之间存在竞态；Debug 重跑 5/5 + Release 通过，ctest 复跑 91/91。非代码缺陷。
- 本轮为纯排查，无代码改动。C0 双配置 + ctest 91/91×2。

## 批507 rail 协议解析安全审计（2026-11-16）

- **触发**：换向审计真机有流量但计数器全 0 的 rail 通道。
- **结论**：rail 解析器全部安全。
  - `ReadRailPduHeader`：`order_length >= kSize(8)` 校验；调用方再校验 `body_size == N` 精确长度；`ByteReader` 越界读返回 false → `NeedMoreData`。
  - `RailClientExecute::parse`：三段 UTF-16 长度和 `total > r.remaining()` 检查覆盖所有切片偏移。
  - `RailGetAppIdRespEx::parse`：固定 512 字节字段 + `body_size == kBodySize` 精确匹配。
  - `window_id` 仅作 map key，无数组索引。
- **真机计数器全 0 的原因**：服务器策略（只发 HandshakeEx+Sysparam，不发 WindowMove/ExecResult），非客户端缺陷。
- 本轮为纯审计，无代码改动。C0 双配置 + ctest 91/91×2。

## 批508 缩放/位图/音频解码器安全审计（2026-11-16）

- **ResampleArea/CachedAxis**：taps 由 `s < sn` 显式钳制，`NearestIndex` 放大时返回 `[0,sn-1]`；源像素访问恒在界内。**无越界**。
- **bitmap.cpp PixelToRgba**：8bpp 分支 `idx=s[0]*3<=765`；调用方 `DecodeRawBitmap`/`DecodeRleBitmap` 入口校验 `palette->size() >= 768`。**无越界**。
- **rdpsnd SndPcmFrameBytes**：拒绝 channels/bits_per_sample 为 0 或非 8 倍数；下游交叉校验 `channels > 2`、`block_align != frame_bytes`、`avg_bytes_per_sec`；64-bit size_t 下最大约 512MB 无溢出。**无风险**。
- **plan.md 过时标注修正**：批464「16bpp/8bpp/4bpp/1bpp 指针未支持」中 16bpp 已于批465/466 实现（RGB565 + Scale5/Scale6），已标 [x] 并注明仍缺 8/4/1bpp。
- 本轮无产品代码改动（仅记忆文件）。C0 双配置 + ctest 91/91×2。

## 批509 CredSSP/NTLM 安全层审计（2026-11-16）

- **TSRequest DER**：`Reader::ReadExpected` 每层做 `remaining() < length -> kTruncated`；嵌套 SEQUENCE/OCTET STRING 长度链保证 `tok_len <= tok_tag_len <= item_len <= list_len <= content_len`。**全有界**。
- **NTLM ReadSecBuf**：`offset > size || len > size - offset` 防溢出双检查；且 `len != 0 && offset < header_size -> kMalformed`。**全有界**。
- **ChallengeMessage/AuthMessage**：UTF-16 长度奇偶校验（`len % 2 != 0 -> kMalformed`）；AV 对解析 `off + len > size -> kTruncated`。**全有界**。
- **桌面 GDI 抖动**：`desktop_gdi_pixel_matches_getpixel` 真实屏幕采样竞态，Debug 复跑 3 次结果不稳（checks 89/90/96）。属测试环境依赖，非产品缺陷；本轮未改代码。C0 双配置 + Release ctest 91/91。

## 批510 desktop_gdi 抖动测试确定性重写（2026-11-16）

- **缺陷**：`desktop_gdi_pixel_matches_getpixel` 原实现做两次独立屏幕读取（`source->Capture()` + `GetPixel`），采样间隔内任何重绘（光标闪烁/时钟）导致断言失败。Debug 复跑 checks 89/90/96 不稳。
- **修复**：改为单次 BitBlt 到自建 DIB，然后从**同一块位图内存**读原始 BGRA，并与同一内存 DC 上的 `GetPixel` 比较——两者同源，竞态消除。移除对 `source->Capture` 的依赖（转换契约由 raw bits vs GetPixel 钉死）。
- **验证**：Release 8/8、Debug 5/5 全绿；ctest 91/91×2。
- **偏差纠正记录**：第一次修改仍保留 `source->Capture`（第二次屏幕读取），Release 2/5 失败；已识别并移除。
- **教训**：对比两个独立采样的断言本质竞态；必须让两侧读同一份数据。抖动未根治前不得报完成。

## 批511 desktop_gdi 转换函数提取 + CheckFrame 内容依赖修复（2026-11-16）

- **偏差纠正**：批510 移除 `source->Capture` 调用后，测试不再覆盖生产转换路径——按第11条属未纠正偏差，本轮修复。
- **产品改动**：把 DIB→RGBA 转换提取为纯函数 `rtsc::server::Dib32ToRgba(src,dst,count)`（[READ:include/rtsc/server/desktop_gdi.h]），`Capture` 改调它；新增确定性测试 `desktop_gdi_dib32_to_rgba_swaps_channels`（已知输入字节 → 断言 B/R 交换 + alpha 0xFF）。
- **同型缺陷**：`CheckFrame` 的 `!all_zero`/`!all_same_pixel` 依赖实时屏幕内容——纯色桌面即失败（Debug 稳定复现 5/5）。删除内容断言，只保留尺寸契约（`Capture` 成功 + 精确字节数）。
- **变异 RED→GREEN**：`Dib32ToRgba` 去掉 B/R 交换 → `dst[0]==0x33 (got 17)` FAIL；恢复 → GREEN。
- **教训**：环境依赖断言必须成批排查；移除竞态时不得同时移除生产路径覆盖——应提取可测纯函数两全。

## 批512 drdynvc CloseChannel 未知通道守卫 + 测试环境依赖排查（2026-11-17）

- **缺陷**：`DrdynvcClient::CloseChannel` 对未知/已关闭 id 无守卫，直接向服务器发送 DYNVC_CLOSE——协议违规（服务器从未创建该通道）。对比 `SendChannelData`（429-439）与 `OnClose`（407-409）均有完整三态判断。
- **修复**：加入 `open_channels_.count==0 && pending_.count==0` 守卫；新增 `refused_close_count_` 计数器与 `refused_close_count()` 访问器；不触碰 `closing_` 簿记（未发 CLOSE 故无响应可等）。
- **测试**：`drdynvc_local_close_refused_for_unknown_channel`（两次调用均无 chunk + 计数 1→2）。
- **变异 RED→GREEN**：移除守卫 → `cap.chunks.size()==0 (got 1)` + `refused_close_count()==1 (got 0)` FAIL；恢复 → GREEN。
- **同型排查**：全部 9 个 screen-sampling 测试均经 `HaveInteractiveDesktop` 守卫；`test_rdp6.cpp:704` 用固定编码数据（非实时屏幕）；`test_desktop_input.cpp` 用 fake sink（无真实 SendInput）。无其他环境依赖断言。
- **验证**：Release 5/5、Debug 全绿；ctest 91/91×2。
- **W8 偏差纠正**：本轮开头发现 discover.md/process.md 存在 U+FFFD（写入编码损坏），已修复为 UTF8 no BOM 且 U+FFFD=0。
- **教训**：`void` 返回的 API 缺少拒绝信号时，协议违规路径静默——应统一提供 refused 计数器，与 `SendChannelData` 对称。

## 批513 RdpGfxClient OnChannelClosed frame state leak + 工作区垃圾清理（2026-11-17）

- **缺陷**：`RdpGfxClient::OnChannelClosed` 清除 `channel_opened_/ready_/caps_` 但保留 `current_frame_id_/frame_open_`。服务器关闭 Graphics 通道后，旧帧状态泄漏到下一会话：新通道上先到的 END_FRAME 会与旧 id 匹配并被误计为已解码。
- **修复**：`OnChannelClosed` 补清 `current_frame_id_=0; frame_open_=false`（与 `Reset()` 一致）。
- **TDD**：先写失败测试 `rdpgfx_client_close_resets_frame_state`（START_FRAME 开帧 → CLOSE → 断言 frame_open/current_frame_id 归零）；RED 确认后修。
- **变异 RED→GREEN**：移除两行清理 → `!frame_open()` FAIL + `current_frame_id()==0 (got 5)` FAIL；恢复 → GREEN。
- **审计结论**：DispatchWire 对全部 18 个 server→client PDU 均有处理；kFrameAcknowledge/kCapsAdvertise/kQoeFrameAcknowledge 为 client→server only，正确丢弃；CAPS_CONFIRM 在 ready_ 门之前处理。
- **工作区清理**：`.tmp/q262` 残留（早期崩溃遗留），已删；全部 35 个 untracked 均为合法源码（非垃圾）。
- **教训**：`Reset()` 与 `OnChannelClosed` 是两条独立的会话死亡路径，任何 per-session 状态必须在两处都清零——否则 channel-close-without-reconnect 路径泄漏。

## 批514 DisplayControlClient OnChannelClosed pending layout leak + DVC 状态对称性排查（2026-11-17）

- **缺陷**：`DisplayControlClient::OnChannelClosed` 清 `channel_opened_/ready_/caps_` 但保留 `pending_/has_pending_`。SetMonitors(!ready) 缓存布局后通道被关，下一会话 CAPS 到达即触发 SendPending()，把旧会话的监视器布局套到新会话上（新 caps 兼容时可通过校验）。
- **修复**：`OnChannelClosed` 补清 `pending_.clear(); has_pending_=false`，与 `Reset()` 对称。
- **TDD**：先写失败测试 `display_control_close_drops_pending_layout`；RED 确认后修。
- **变异 RED→GREEN**：移除两行清理 → `!has_pending()` FAIL；恢复 → GREEN。
- **系统性排查（批513 教训推广到全部 DVC 客户端）**：
  - rdpgfx：已修（批513）；OnChannelClosed 不清 channel_id_ 是**有意**（服务器发起通道，等重开）。
  - display_control：本次修复；同样有意保留 channel_id_（Start 已 started_ 守卫）。
  - rdpusb：OnChannelClosed(control) 清 control_channel_/state_/devices_/channel_to_device_；**version_/last_device_channel_/request_completion_* 未清**——均为诊断 accessor，无协议影响，记为低优先级待办。
- **教训**：每个 per-session 状态字段都必须在 Reset() 与 OnChannelClosed 两条死亡路径同时清零；新增字段时须同步更新两处。

## 批515 RdpUsbClient OnChannelClosed 诊断状态清零 + 静态通道 Reset 完整性排查（2026-11-17）

- **缺陷**：`RdpUsbClient::OnChannelClosed(control)` 未清 `version_/last_device_channel_/request_completion_*/request_completion_valid_`——旧会话的 DVC 版本与设备通道 id 会作为新会话的值被上报（Reset() 已清，两路径不对称）。
- **修复**：补清四个字段，与 `Reset()` 对称。
- **TDD**：先写失败测试 `rdpusb_control_channel_close_resets_session_diagnostics`（喂 DYNVC_CAPS 设 version_=1 + AddDevice 设 last_device_channel_ → CLOSE → 断言归零）；RED 确认后修。
- **变异 RED→GREEN**：移除四行清理 → `version()==0 (got 1)` + `last_device_channel()==0 (got 2)` FAIL；恢复 → GREEN。
- **静态通道排查结论（批514 不足项收尾）**：cliprdr/rail/rdpdr/rdpsnd 四个静态通道客户端**只有 Reset() 一条死亡路径**（无 OnChannelClosed），逐字段核对全部完整：
  - cliprdr：634-690 覆盖 reassembler + 全部会话标志 + 临时目录/锁定 id + 计数器。
  - rail：RailChannel::Reset 覆盖 reassembler + 计数器；RailClient::Reset 覆盖 window/appid/exec/handshake + pending_exec；`client_flags_/work_area_/app_ids_` 是本地配置，有意保留。
  - rdpdr：290-330 覆盖 phase/client_id/version/device_replies/open_files/serial/printer/file_paths/pending_delete + scard_generation 递增。
  - rdpsnd：25-49 覆盖 reassembler/pending_wave/skip_wave_body/close_received/formats/selected_format/server_version + 全部计数器。
- **教训**：「会话死亡路径」不止一条——动态通道有 Reset()+OnChannelClosed 两条，静态通道只有 Reset() 一条；新增 per-session 字段时必须枚举所有死亡路径逐一清零。

## 批516 Client::ResetForReconnect 未清 slowpath_rejected_pdu_dump + 重连接线排查（2026-11-17）

- **缺陷**：`slowpath_rejected_pdu_dump_` 只保存「第一个」被拒绝的 PDU（捕获处用 `empty()` 门控）。`ResetForReconnect()` 未清它，导致重连后新会话的畸形 PDU 因 dump 非空而**永远不被采集**——诊断信息停止描述活会话。
- **修复**：`ResetForReconnect()` 补 `slowpath_rejected_pdu_dump_.clear()`。
- **TDD**：先写失败测试 `client_reconnect_clears_rejected_pdu_dump`（构造 totalLength≠size 且 pdu_type2=kUpdate 的 PDU → 触发 InvalidLength → 落入 dump 分支；RED 确认后修）。
- **变异 RED→GREEN**：移除 clear → `dump().empty()` FAIL；恢复 → GREEN。
- **重连接线排查结论**：main.cpp:2652-2687 重置 cliprdr/rdpdr/rdpsnd/rail/drdynvc/rdpgfx/disp_client/rdpusb 全部通道 + client.ResetForReconnect 覆盖 fastpath_reassembler/graphics 指针/input RTT（本轮补 dump）；Clipboard 为无状态外观；HostFileSystem 由 RdpdrClient::Reset 逐个 Close（析构亦安全）；audio_sink 是播放设备非协议状态；graphics 计数器为进程期累计诊断（有意不清）。**无其他缺口**。
- **教训**：带 `if (empty())` 门控的「首样本」快照在跨会话场景下必须随会话死亡清零，否则语义从「本会话首个」漂移为「进程首个」，且无任何报错——是静默的诊断失效。

## 批517 rejected_pdu_sink_ 测试覆盖补齐（2026-11-17）

- **背景**：批516 不足项——`rejected_pdu_sink_`（GUI 用的逐次拒绝证据通道）无任何测试覆盖。
- **动作**：新增 `client_rejected_pdu_sink_fires_per_rejection`，断言 (a) sink 在每次畸形 PDU 都触发（区别于 dump 的首样本门控）、(b) 载荷是 MCS user_data（不含 TPKT/X.224/MCS 帧头）。
- **假绿识别与纠正（第16条）**：首次变异用 `dump_.size() < 65` 作门控——因 dump 被截断到 64 字节，条件恒真，**变异未使测试变红 → 假绿**。改用 `slowpath_parse_fail_count_ == 1` 门控后 RED 确认（`calls==2 (got 1)`）。已识别并重新验证。
- **结论**：产品代码无缺陷（sink 本就每次触发），本轮纯补测试覆盖。
- **教训**：变异测试本身可能无效——若变异体不改变被测行为的观测结果，测试即假绿。变异后必须确认「测试真的变红」，否则该轮变异等于没做；应换一个真正影响判定的变异体。

## 批518 重连后 monitor layout 不重应用（已知缺口，未修）+ Client/ConnectionDriver 状态排查收尾（2026-11-17）

- **排查结论（本轮无产品改动）**：
  - `Client` per-session 状态：`rail_channel_id_`（缓存，失败时不更新——见下）、`has_input_pending_/has_rtt_/rtt_ms_`（已清）、`fastpath_reassembler_`（已清）、`slowpath_rejected_pdu_dump_`（批516 已清）、graphics 指针态（已清）；`activity_id_` accessor 无调用者（死诊断，按 C4/C9 不投机删除）；`frame_times_` 为自过期滑动窗；各计数器为进程期累计诊断。
  - `ConnectionDriver::ResetForReconnect`：machine/security/standard/licensing/session/plain_buf/client_info_sent/standard_rdp/io_channel_id/unrouted_channel_count 全清；channel_handlers_/session_pdu_handler_/credentials_/security_config_ 有意保留；`licensing_`/`session_` 以 `.reset()` 重建（无泄漏）。**完整**。
- **已知缺口 A（不可达，暂不修）**：`Client::StartRailChannel` 在 `ChannelIdForName` 返回 0 时直接 return，不更新 `rail_channel_id_`。同一 Client 实例若从「有 rail」变为「无 rail」，缓存会残留旧 id。当前代码库中同一进程重连使用同一 `ConnectMachine` 配置（channel_names 不变），**该路径不可达**；且入站需 handler 注册（id==0 时不注册），故也无法触发送出。无可达失败测试 → 不改（G2/最小改动）。
- **已知缺口 B（真实但无法单元测试，暂不修）**：`Client::Connect` 的 Deactivation-Reactivation 分支（client.cpp:327-335）只按 `desktop_width/height` 调 `Resize`，**未重新应用 monitor layout**。`monitor_surfaces_` 会保留上一会话的每监视器尺寸；服务器在重连时改变多监视器布局（非 RDPGFX 会话）时表面尺寸将过期。RDPGFX 会话由 `ApplyRdpGfxResetGraphics`（graphics.cpp:1707）从服务器 RESET_GRAPHICS PDU 重新安装布局，不受影响。
  - 我尝试在 Connect() 内补 `set_monitor_layout`（库侧、可测性更好），但现有测试基建**无法构造「Client::Connect 成功 + has_monitor_layout()==true」的场景**：`test_client.cpp` 的 MakeDriver 无 rail/monitor；`test_rail_client`/`test_multimon` 的 DriveToActive 直接驱动 driver_.OnData 绕过 Client::Connect；loopback 服务器不支持 monitor layout。按 C1/G2「无可验证路径不改码」，已回退该改动（与改前备份逐字节一致）并如实记录。
- **C0**：Release+Debug 0 err 0 warn；ctest 91/91×2。
- **教训**：并非所有识别出的缺口都应立即修——「不可达」与「不可测」两类必须先落到 plan.md 待办并说明验证方法，否则改码无法验证即违反 C1。

## 批519 plan.md 事实性过时条目修正（Gateway「零接线」等）（2026-11-17）

- **动因**：批481 教训要求「按功能清单逐项对照」。抽查 Gateway 时发现 plan.md 三处与源码矛盾。
- **核实证据（逐条读源码）**：
  - `CreateGatewayTransport` 有 4 处引用，实际调用点 main.cpp:1468（初始）+ :2627（重连）→ plan.md:274/507/646 的「零接线（死代码）」**是错的**。
  - gateway 测试 128 个（test_gateway.cpp），并非未验证。
  - 旧审计发现 P1-1/3/4/5/6、P2-7/8/9 **均已解决**（Host authority :368/:416；方向性 :454；Content-Length :437-439；ReadChunked gateway_transport.cpp:1168；证据头常量 gateway.h:144-149；method 默认 gateway.h:158；parse_challenges gateway.cpp:1006；RFC1982 gateway_transport.cpp:18-20/:146）。
  - 仍开放：P1-2 CreateTunnel SOAP（属「非完整 RDGSP」）、P2-10/11/13、P3-12（部分）、S5（当前不可达）。
  - S3 已缓解：网关 TLS strict 默认 + --gateway-insecure/--gateway-trust/SPKI pin（main.cpp:1464-1468）。
- **动作**：plan.md 三处改为与源码一致并附证据；审计小节每条标注「已解决（含实现位置）」或「仍开放」。
- **教训**：记忆文件会腐烂。凡「未接线/死代码/未实现」这类强断言，在引用前必须回源码复核——本轮正是靠复核推翻了 plan.md 自己的三条结论。W8 不只是裁剪，也必须**纠错**。

## 批520 plan.md 功能清单第二波纠错（音频/USB/drdynvc/输入设备）（2026-11-17）

- **动因**：延续批519「按功能清单逐项对照」方法。
- **核实结果（逐条读源码）**：
  - **音频 rdpsnd**（plan.md:459 原标 [ ]）：服务端→客户端播放**全实现**（Server Formats/Training/Wave/Wave2/Volume/Close + Quality Mode；`src/channel/rdpsnd_client.cpp` 17KB）。`.rdp audiomode` 与 `--no-audio` **已接线**（main.cpp:1319-1321 → `BuildStaticChannelNames` :431 决定是否广播 rdpsnd 通道）。→ 改为 [~] 并列出未实现的子项。
  - **USB 重定向**（原并入 [ ]）：**已接线**（`RdpUsbClient` main.cpp:2102-2116 + `UsbGateEnabled` 门 + 循环内 `AddDevice` :2722；test_rdpusb **111 用例**）。→ 改为 [x]，仅真机 I/O 闭环待验证。
  - **drdynvc**（plan.md:460 原标 [ ]）：**早已实现并接线**（main.cpp 59 处引用；caps/创建/数据/压缩/关闭全链；批512 守卫；test_rdpusb 内含其用例）。→ 改为 [x]。
  - **输入设备**（plan.md:465 原标 [ ]）：键盘/绝对鼠标/滚轮 [x]；**相对鼠标编码器存在但未接线**——`proto::EncodeRelativeMouseEvent`（input.cpp:54）在 client.cpp:423 被 import，却在 slow-path(:347-413) 与 fast-path(:427-470) 两个 switch 中均无 `kRelative` 分支，且 `ui::InputEvent::Kind`（window.h:172-182）无对应枚举 → 「已实现未接线」缺口；**触摸无任何事件类型**。
- **动作**：plan.md 三处功能条目按核实状态改写并附实现位置。
- **教训**：plan.md 的 `[ ]` 不区分「未实现」与「未接线/未验证」，会把已完成工作误报为缺失，也会掩盖真正的实现缺口（如相对鼠标）。必须用源码证据替代状态标记。

## 批521 相对鼠标接线（kRelative 全链）+ InputEvent/慢路径编码器补齐（2026-11-17）

- **缺口**（批520 发现）：`proto::EncodeRelativeMouseEvent` 已实现但输入路径未接线；`SlowPathInputEventType::kMouseRel=0x8004` 存在但**慢路径编码器完全缺失**。
- **行为规格（给定-当-则）**：给定 `InputEvent{kRelative, dx, dy}`；当调用 `EncodeInput`/`EncodeSlowPathInput`；则产出 fast-path `TS_FP_RELPOINTER_EVENT`（eventHeader=(5<<5)|flags，**无 pad**，7 字节体）与 slow-path `TS_POINTERX_EVENT`（messageType 0x8004，6 字节体 flags+dx+dy）。
- **改动**：
  1. `ui::InputEvent::Kind` 增 `kRelative` + `int16_t dx/dy` 字段（window.h:177-198）。
  2. `proto::EncodeSlowPathRelativeMouseEvent`（input.cpp:129-138，声明 input.h:109-111）。
  3. `Client::EncodeInput` 快路径分支 + `EncodeSlowPathInput` 慢路径分支各补 kRelative（client.cpp:357-360 / :447-451）。
- **TDD RED→GREEN**：先写测试得编译失败（kRelative 不存在）→ 实现后首轮因我算错布局（误以为 eventHeader 是低 3 位、误以为有 pad 字节）得 4-10 个 CHECK FAIL → 核对 `EventHeader=(code<<5)|flags` 与规范体长度后修正期望值 → GREEN。
- **变异 RED→GREEN**：把 kRelative 快路径改回绝对编码 → `fp[2]==0xA0 (got 32)` FAIL；恢复 → GREEN。
- **教训**：写字节级协议测试前必须先读**编码器本身**（`EventHeader` 的移位、体长度），否则会把自己的实现错误当成产品缺陷去「修」——本轮我两次算错布局，都靠回读源码纠正，而不是改产品代码。

## 批522 调试输入通道接入相对鼠标（mousemove_rel）（2026-11-17）

- **背景**：批521 补了库侧 kRelative 编码，但**无任何生产者**——窗口后端只产绝对移动，导致该能力无法被验证或触发。
- **行为规格**：给定 JSON `{"kind":"mousemove_rel","dx":-3,"dy":7}`；当 `ParseInputEvents` 解析；则产出 `InputEvent{kRelative, dx=-3, dy=7}`。缺任一 delta 即拒绝（不可臆造缺失轴为 0）。
- **改动**：
  1. `InputEventSpec::Kind::kMouseRelative` + `int dx/dy`（gui_debug_host.h:89-90/99-100）。
  2. `ParseInputEvents` 增 `"mousemove_rel"` 分支，两 delta 均为必填（gui_debug_host.cpp:523-534）。
  3. `ToUiInputEvent` 增 kMouseRelative → kRelative 映射（gui_debug_host.cpp:610-616）。
- **为何选调试通道**：它是现存唯一可注入任意输入事件的路径，能让批521 的编码器端到端可验证；窗口后端的 raw-input 模式属另一特性（需先定行为规格与平台范围）。
- **TDD RED→GREEN**：首轮 `events.size()==1 (got 0)` FAIL → 实现后 GREEN。
- **变异 RED→GREEN**：把相对事件映射为绝对移动 → `ev.kind==kRelative` + `dx/dy` 三个 CHECK FAIL；恢复 → GREEN。
- **教训**：加了编码能力却不提供任何生产者，等于交付了不可达代码。接线类改动的完成定义必须包含「存在可达的触发路径」，否则只能算半完成。

## 批523 kRelative 消费点穷尽审计 + 服务器侧注入边界定性（2026-11-17）

- **动因**：批522 收尾标注「真实用户仍无法使用相对鼠标」。本轮评估该缺口能否在本轮闭环。
- **评估结论（不改码，附证据）**：
  1. **GUI 侧真实相对模式 = 多组件特性**：需 Win32 `RegisterRawInputDevices`/`WM_INPUT`（全后端零命中，实测计数 0）+ 新 `kCmdToggleRelativeMouse` + 菜单项 + `menu_state` 字段 + delta 状态机；X11/Wayland 无对应实现 → 平台不对称。属新特性而非缺口修复，须先与用户对齐范围（G1）。
  2. **由绝对位移推导相对位移不可行**：Win32 `WM_MOUSEMOVE` 只给客户端绝对坐标（window_win32.cpp:495-518）；边缘截断 + 无指针锁定 → 位移有损。FreeRDP 等采用 raw input 正是此因。
  3. **服务器侧拒绝注入是刻意 v1 边界**：`desktop_input_map.cpp:150-158` 注释明确说明相对位移受系统鼠标速度与阈值缩放（至多 4x），注入值不等于发送值，故 v1 不注入。且 `rtsc_server` 是自建测试服务器，真实 Windows RDS 自行处理相对鼠标 → 非客户端缺陷。
- **kRelative 消费点穷尽审计（确认无漏接）**：
  - `Client::EncodeSlowPathInput`（client.cpp:357）与 `EncodeInput`（:446）已接。
  - `ApplyZoomInput`（view.cpp:214-284）有 `default:` → kRelative 不消费、正常转发（正确：相对位移不应被本地缩放拦截）。
  - main.cpp:3135/3185 的重映射分支不含 kRelative → **跳过重映射是正确的**（相对事件无绝对位置可映射）。
  - main.cpp:3164-3169 缩放到默认分支 → kRelative 不消费 → 转发。
- **编码器↔解码器一致性**：批521 编码器（input.cpp:54-62/:129-138）布局 `flags(2)+dx(2)+dy(2)` 与服务器解码器（server.cpp:2096-2110/2204-2222）及服务器测试手写体（test_server.cpp:1929-1936）同构；两侧各有独立测试钉死字节。
- **教训**：并非所有「缺失」都是缺陷——有的是刻意范围边界（v1 不注入），有的是新特性（raw input 模式）。把两者当缺陷去修，要么越界改坏既有设计，要么引入平台不对称；正确定性比交付数量重要。

## 批524 INPUT_FLAG_MOUSE_RELATIVE 门控补齐（批521 协议合规收尾）（2026-11-17）

- **缺口**：`capabilities.h:305` 的注释表列了 `0x0080 INPUT_FLAG_MOUSE_RELATIVE`，但**全代码无该常量、无门控**。批521 接了相对鼠标编码，却未按规范在服务器未广告该位时拒绝发送——规范中相对事件与绝对事件体布局不可区分，误发会把远端光标移到 `(dx,dy)` 而非按位移移动。
- **规格**：[MS-RDPBCGR] 2.2.8.1.1.3.1.1.4 / 2.2.7.1.6——相对指针事件仅在服务器广告 `INPUT_FLAG_MOUSE_RELATIVE` 时合法；未广告则丢弃并计数（照 HWHEEL 既有模式）。
- **改动**：
  1. `InputCapabilitySet::kInputFlagMouseRelative = 0x0080`（capabilities.h:332-334）。
  2. `ConnectionDriver::server_supports_relative_mouse()` + 测试覆盖用 override（connection_driver.h:155-171/275-278）；override 优先于 session，使无握手对端的单元测试可验证。
  3. `Client::EncodeInput` 与 `EncodeSlowPathInput` 两处 kRelative 分支加门控 + `dropped_relative_mouse_count_`（client.cpp:357-366/455-464）；访问器 client.h:209-214。
  4. `SessionSetupMachine::SetServerInputFlagsForTest`（session_setup.h:162-164）+ `Client::SetServerInputFlagsForTest` 转发（client.h:48-52）。
- **TDD 连带修正**：批521 的编码器测试在无会话时会被新门控拦截 → 该测试改为先 seed 能力位再验编码字节；新增 `client_relative_mouse_is_gated_on_server_support` 钉住负例。
- **变异 RED→GREEN**：移除快路径门控 → `EncodeInput(rel).empty()` + `dropped_relative_mouse_count()==1 (got 0)` FAIL；恢复 → GREEN。
- **教训**：实现一个协议特性时必须连同**能力门控**一起交付，否则特性在真实服务器上可能产生错误行为；「能编码」不等于「可以发送」。

## 批524b：双路径门控的独立变异 + 工作区清理（2026-11-17）

- **假绿发现**：批524 的变异只移除**快路径**门控；慢路径 `EncodeSlowPathInput` 的 kRelative 分支有独立 switch，删掉其门控测试仍全绿 → 典型「改坏仍绿即假测试」。
- **修正**：负例测试补 `EncodeSlowPathInput(rel).empty()` + `dropped_relative_mouse_count()==2`；变异移除慢路径门控 → `empty()` FAIL + `count==2 (got 1)` FAIL。
- **判据补充（并入既有「变异必须证伪关键判定」条）**：**同一条规则在 N 处实现时，每处都要有独立变异**；只证伪一处会让其余处成为未设防路径。双实现=两个独立变异，不是一个变异加一个复用断言。
- **工作区清理**：删除 7 个未跟踪 `.obj` 探针产物（`evidence/capabilities/redlit_walk.obj`、`evidence/tls/{loopback_schannel,probe_conninfo,verify_t3,verify_traps}.obj`、`evidence/input-inject-mapping-{harness,probe}.obj`）；`git ls-files --error-unmatch` 逐一确认未被跟踪（避免误删交付物）。`.tmp` 已空。

## 批525：INPUT_FLAG_MOUSEX 门控（同型排查产出，2026-11-17）

- **发现路径**：批524 修 `INPUT_FLAG_MOUSE_RELATIVE` 时做同型排查——把客户端实际发送的每个输入事件对照规范表格逐条核对。MOUSEX/UNICODE/QOE 三个标志均无门控。
- **规格取证（webfetch 规范原文）**：
  - `TS_POINTERX_EVENT` 页首：「Support for the Extended Mouse Event is advertised in the Input Capability Set」；2.2.7.1.6 `INPUT_FLAG_MOUSEX=0x0004` = 「support for Extended Mouse Event notifications」。
  - `TS_UNICODE_KEYBOARD_EVENT` 页首同样写「Support ... is advertised in the Input Capability Set」，但该能力在真机服务器 0x0035 中已广告，且 Unicode 是**唯一**能输入布局外字符的路径，丢弃它会静默丢字 → 本批只记为待办，不改行为。
- **改动**：`ConnectionDriver::server_supports_mousex()`（override 优先，与 relative 同构）；`EncodeInput`/`EncodeSlowPathInput` 两处 kMouseButton 分支加门控 + `dropped_extended_button_count_`；访问器 client.h:223-231。
- **TDD**：新增 `client_counts_dropped_extended_button_events`（负例 + 正例 seed 后放行 + 普通按钮不受门控）；`client_encodes_xbuttons_as_extended_mouse_events` 改为先 seed MOUSEX（照批521 同型修正）。
- **变异（两处各自证伪）**：移除快路径门控 → `EncodeInput(x1).empty()` + count got 0 FAIL；移除慢路径门控 → `EncodeSlowPathInput(x1).empty()` + count got 1 FAIL；恢复 GREEN。
- **验证**：Release 5/5、Debug 全绿（43 tests / 263 checks）；ctest 91/91×2。
- **真机影响**：目标服务器 inputFlags=0x0035 含 0x0004，故当前真机无行为变化；未广告该位的服务器此前会收到无法解码的 X 事件。
- **教训**：能力门控的同型排查不能只查「新加的那个」——必须枚举**全部**客户端可发送事件类型 × 服务器标志表，逐一核对。X 按钮的事件类型由 `ev.button` 推导而非独立 Kind，是最容易漏的一类。

## 批526：门控输入丢弃的可观测性接线（2026-11-17）

- **缺陷形态**：批523/524/525 引入三个门控计数器 `dropped_hwheel_count_` / `dropped_relative_mouse_count_` / `dropped_extended_button_count_`，**生产代码零消费者**（grep 全仓仅测试读取）。计数器存在但操作员看不到 = 与不存在等价——未广告 INPUT_FLAG_* 的服务器表现为「点击/移动无反应」，无任何线索。
- **对照既有模式**：同文件 `fastpath_parse_fail_count` 等已接入 main.cpp:3515 的 `pdus:` printf 行；本次照该模式补 `input gates:` 行 + DebugSnapshot 三字段 + state JSON 三键。
- **改动**：
  1. `DebugSnapshot` 增 `input_dropped_hwheel/input_dropped_relative/input_dropped_extended_button`（gui_debug_host.h:58-65）。
  2. `ExecuteGuiCommand("state")` JSON 增三键（gui_debug_host.cpp:178-184）。
  3. main.cpp 填充三字段（:2436-2439）+ 诊断 `input gates:` printf（:3635-3641）。
- **变异 RED→GREEN**：移除 JSON 三行 → `reports_every_field` FAIL 3 项；恢复 GREEN。
- **验证**：Release 5/5、Debug 全绿（65 tests / 259 checks）；ctest 91/91×2；C0 双配置 0 error 0 warning。
- **判据补充**：「计数器必须可观测」不是可选的收尾——**新增计数器的同一批必须同时接线到至少一个生产输出通道**（printf / JSON / 日志），否则按未完成处理。这与 plan.md 待办「GUI 侧逻辑无单元测试目标」不同：本例经 DebugSnapshot 暴露后已被测试钉住。

## 轮次307：UNVERIFIED 标记清点（2026-11-17）

对 src/include 全部 `UNVERIFIED|TODO|FIXME|XXX|HACK` 标记做穷尽枚举，共 **2 处**，逐一取证：

1. **`src/ui/window_win32.cpp:127` `VK_SNAPSHOT // unverified: may be 0xE0 0x37 or plain 0x37`**
   - 行为判定：**正确**。`IsInherentExtendedVirtualKey(VK_SNAPSHOT)=true` 使合成消息置 extended=true；真实消息的 lParam bit24 为权威。
   - 官方取证（webfetch Win32 about-keyboard-input，已存 docs/spec/input-injection-evidence.md:93-94）：Print Screen 属扩展键集合；扫描码表「Keyboard PrintScreen = `0xE037` / `0x0054 *Note 1`（SysRq 于 Alt+PrintScreen）」。
   - 本仓实测（evidence/input-inject-mapping-probe.txt:16）：`MapVirtualKeyW(VK_SNAPSHOT, MAPVK_VK_TO_VSC_EX)=0x0054`（本机布局给 SysRq 码）。
   - **注释表述不精确**：「set-1 scancode (0x37)」遗漏 Alt+PrintScreen 走 0x0054 的 SysRq 变体；但 UNVERIFIED 标签本身成立（本机 MapVirtualKey 不回 E037，与公开表矛盾，需真机定论）。**不改代码**（行为经 lParam bit24 权威），仅记录取证。
2. **`src/ui/window_wayland.cpp:30`** —— 误报（`XXXXXX` 是 mkstemp 模板，非标记）。

- **方法沉淀**：UNVERIFIED 标签的裁决必须**同时**给出①规范/官方文档证据 ②本仓实测证据 ③行为是否正确 三分量；任一缺失不得下「可改可不改」的模糊结论。

## 批527：GUI 诊断 trace 文件句柄泄漏 + RAII FileTrace（2026-11-17）

- **缺陷**：`RTSC_PDU_REJECT_TRACE`（main.cpp:1519）与 `RTSC_DVC_TRACE`（:1946）两个 `std::FILE*` **从不 fclose**——grep 零命中。会话内 early-return 路径（连接失败 :1846、无窗口后端 :2256、bounded run :3748 等）全部绕过任何尾部清理，句柄泄漏到进程结束。
- **取证（独立探针）**：正常退出时 CRT 会 flush 缓冲（探针实测 21B 落盘），故「丢证据」不成立；但句柄仍泄漏，违反 D9「销毁必须幂等、资源必须释放」。探针隔离在 %TEMP%，未用被测代码自证。
- **改动**：新增 `tools/rtsc_gui/file_trace.{h,cpp}`——RAII guard，析构 Close()，Close 幂等（置 null+已毁标记），WriteHexLine 写一行并立即 fflush；main.cpp 两处改用 FileTrace；CMakeLists 加 `rtsc_file_trace_tests` target（ctest 91→92）。
- **变异（假绿识别）**：第一次变异移除 fflush → 测试仍绿（对「已关闭文件」不可观测）= 无效变异；改坏关键判定（移除析构 fclose）→ `file_trace_closes_on_destruction` FAIL（文件缺失）→ 恢复 GREEN。
- **验证**：Release 5/5、Debug 全绿；ctest **92/92×2**；C0 双配置 0 error 0 warning。
- **判据补充**：**变异必须选在被测行为可观测的判定上**；移除非观测点（如仅影响崩溃时序的 fflush）造成的「红」不成立，必须重选变异点。判据：变异后若测试仍绿，先怀疑变异点不可观测，而非直接判假测试。

## 批528：WriteHexLine 无界回归修复（批527 同型自查产出，2026-11-17）

- **缺陷**：批527 用 `WriteHexLine` 替换 dvc_trace 时，**丢弃了原有的 4096 字符栈缓冲上限**（备份 main.cpp:1968 `n < sizeof(line)-4`）。原实现对 >~1365B 的 PDU 截断每行；新实现改为逐字节 `fprintf`，对 8KB 的 clipboard/rdpdr PDU 会渲染出 2.4 万字符的单行并触发流缓冲重分配。
- **判定依据**：证据文件的价值在「单行 = 一个可诊断单位」；无界单行使长 PDU 淹没文件且丢失旧防护语义。属批527 引入的**行为回归**（非新需求）。
- **改动**：`FileTrace::WriteHexLine` 增 `max_bytes` 形参（默认 `kDefaultMaxBytesPerLine=1365`，即旧 4096 字符的字节当量）；超长行仍报真实 `size` 头 + 追加 `...` 标记；`max_bytes=0` 显式无界。
- **变异 RED→GREEN**：把 render 改为恒等于 size（有界失效）→ `out_len<4200` FAIL + `"..."` 缺失 FAIL；恢复 GREEN。
- **验证**：Release 5/5、Debug 全绿（4 tests / 14 checks）；ctest 92/92×2；C0 双配置 0 error 0 warning。
- **判据补充**：**替换既有实现时必须逐项继承其有意义的边界**——批527 只关注「句柄释放」，未核对被替换代码的截断/容量契约，造成静默回归。判据：任何「用 A 替换 B」必须列出 B 的行为契约清单并逐项确认 A 覆盖。

## 轮次309 续：pdu_reject 契约继承修正（批528 自查）

- **自查发现**：给 `WriteHexLine` 加默认 1365 上限后，`pdu_reject_trace` sink 未显式传参 → 被套用新默认值。但批527 前的 pdu_reject_trace **本来就是无界的**（旧代码逐字节 fprintf），其价值恰在于「看到畸形尾部」；默认套上限 = 又一处契约不继承。
- **修正**：pdu_reject sink 显式 `max_bytes=0`（保持无界）；dvc_trace 用默认 1365（恢复旧 4096 字符缓冲语义）。
- **新增测试**：`file_trace_explicit_bound_truncates_while_zero_is_unbounded`——同文件内同时钉住两种契约（0=无界、显式小 bound=截断带标记）。
- **变异 RED→GREEN**：把 `max_bytes==0` 改为截断到 0 字节 → `IN 3: 01 02 03` 与 `A 10: ...` 两处 FAIL；恢复 GREEN。
- **验证**：Release 5/5、Debug 全绿（**5 tests / 18 checks**）；ctest 92/92×2；C0 双配置 0 error 0 warning。
- **判据强化**：同一函数的不同调用点可有**不同**有界契约；默认值必须取「多数调用点的契约」，少数派必须显式覆盖，否则静默改变其行为。

## 批529：客户端计数器可观测性普查（2026-11-17）

- **方法**：枚举 `include/rtsc/**/*.h` 全部 `*count() const` 访问器（243 个），按「生产消费者存在与否」分三档（src/tools 命中 / 仅 tests / 零消费者）。过滤掉纯 getter（`version`/`channel_id` 等）。
- **结果**：**55 个计数器无生产消费者**（零消费者 3、仅测试 52）。批526 同族缺口的规模版。
- **本批接线（3 项，客户端高价值）**：
  1. `Client::dropped_wheel_units_count()` → DebugSnapshot 新字段 + state JSON + `input gates:` printf。
  2. `ConnectionDriver::unrouted_channel_count()` → `outbound-ch:` printf 新增 `unrouted=`。
  3. `RdpsndClient::format_reject_count()/wave_reject_count()` → 新 `audio rejects:` printf。
- **变异 RED→GREEN**：移除 JSON `input_dropped_wheel_units` 行 → `gui_debug_state_reports_every_field` FAIL；恢复 GREEN。
- **验证**：Release 5/5、Debug 全绿（gui_debug 65/260、file_trace 5/18）；ctest 92/92×2；C0 双配置 0 error 0 warning。
- **剩余 20 项客户端计数器**（下批接线）：cliprdr 14（malformed_pdu/monitor_ready/temp_directory/deleted_encoding_context/stash_drop/duplicate/frame_backlog_reject/frame_acknowledge/layout/client_name/client_caps/client_announce/server_capability/ack）、drdynvc 4（refused_close/close_sent/compressed_failure/out_of_order）、rdpdr 2（set_volume/query_volume）。
- **判据**：可观测性普查必须按**通道**批量做（本例 3 客户端 + 5 通道），逐个人工读代码会漏（批526 只发现 3 个即止）。

## 批530：rdpdr/drdynvc 计数器接线 + 上轮归属修正（2026-11-17）

- **上轮偏差修正**：批529 的记忆条目把 `malformed_pdu_count`/`frame_backlog_reject_count` 等误记为 cliprdr；精确复核后实际归属：cliprdr=malformed_pdu/monitor_ready/temp_directory；gateway_transport=ack/duplicate/stash_drop/frame_backlog_reject；display_control=layout；rdpgfx=frame_acknowledge；graphics=deleted_encoding_context。**结论不受影响（仍是无消费者），归属必须以逐项 grep 为准**。
- **本批接线（6 项，沿用通道既有 printf 模式）**：
  1. RdpdrClient：`server_capability/client_announce/client_name/set_volume/query_volume` → 新 `rdpdr announce:` 行。
  2. DrdynvcClient：`refused_close_count` → `drdynvc: reasm_fail=` 行尾增 `refused_close=`。
- **未做变异理由（如实标注）**：main.cpp 输出行无单元测试目标（plan.md:3303「GUI 侧逻辑无单元测试目标」）；C0 双配置 + ctest 92/92×2 已验证编译与全量行为，但**该行文本本身未做变异证伪**——标注 UNVERIFIED-变异。
- **验证**：Release/Debug 0 error 0 warning；ctest 92/92×2。
- **判据补充**：同类批量接线时**归属必须逐项 grep 核实**；凭名称相似度推断会传播错误文档（本例中我已据此写出错误归属，靠复核纠正）。

## 批531：cliprdr/rdpgfx/display-control/graphics 计数器接线（2026-11-17）

- **本批接线 6 项**（沿用通道既有 printf 模式）：
  1. cliprdr `malformed_pdu_count` / `monitor_ready_count` / `temp_directory_sent_count` + graphics `deleted_encoding_context_count` → 新 `clipboard rejects:` 行。
  2. rdpgfx `frame_acknowledge_count` → `rdpgfx:` 行尾增 `frame_ack=`。
  3. display_control `layout_count` → 新 `display-control: layouts=` 行（仅 `disp_client != nullptr`）。
- **编译陷阱**：`deleted_encoding_context_count()` 返回 `size_t`，格式串 `%u` 在 `/W4 /WX` 下触发 C4477 拒绝；改为 `%zu`。**判据：新增 printf 的格式串必须与访问器返回类型逐一匹配，MSVC C4477 是有效门禁。**
- **变异状态**：UNVERIFIED-变异（GUI printf 无测试目标）；C0+C4477 门禁已捕获一处真实类型不匹配。
- **剩余**：gateway_transport 6 项（ack/duplicate/stash_drop/bad_datagram/retry/send 属 UdpTransport；auth_retry/in_retry/frame_backlog_reject 属 RdgspTransport——两者均在 CLI/GUI transport 内，需类型化可达），server-only 若干。

## 批532：gateway 计数器可达性接线 + UdpTransport 定性（2026-11-17）

- **UdpTransport 定性**：全仓仅 `tests/test_gateway.cpp` 实例化（src/tools 零命中），其 6 个计数器（send/retry/ack/duplicate/bad_datagram/stash_drop）是**测试夹具诊断值**，不是 GUI 缺口——从待办清单移除，避免误接线。
- **RdgspTransport 接线**：GUI 以基类指针持有 transport；为读其具体计数器引入**非拥有指针 `gw_transport`**（`dynamic_cast` 于创建处），并在重连 `transport.reset()` **之前**置空（生命周期安全）。新增 `gateway:` 诊断行输出 auth_retry/in_retry/frame_backlog_reject。
- **替代路径比较**：(a) 在 Transport 基类加诊断虚访问器——被否定，会污染纯抽象契约并使 TCP/POSIX 实现被迫提供空实现；(b) main() 内 dynamic_cast 保存具体指针（采用，改动最小且无契约影响）。
- **变异状态**：UNVERIFIED-变异（GUI printf 无测试目标）；但 `gw_transport` 生命周期经「reset 前置空」保证，可用推理审计（无悬垂读取路径）。
- **判据**：**普查产出的「无消费者」项必须区分「生产不可达」与「生产可达但未接线」**——前者接线无意义，后者才是缺口。批529/530 把 UdpTransport 计数器列为待接线是分类不完整。

## 批533：server 协议级输入计数器接线（2026-11-17）

- **缺口**：`Server` 的 `malformed_input_pdu_count` / `unknown_input_event_count` / `input_release_failure_count` 是**协议解码层**计数，不在 `DesktopInputSink::Stats`（注入层）内，因此 `FormatInputStats` 结构上无法携带——三者此前不出现在任何日志行。
- **改动**：新增纯函数 `rtsc::server::FormatServerInputCounters(malformed, unknown, release)`（照 `FormatInputStats` 模式，可测而非 grep）；`rtsc_server_host` 在 once/循环两条收尾路径输出 `server_input: malformed_pdu=.. unknown_event=.. release_failure=..`。
- **变异（含假绿识别）**：首次变异直接删除 `release_failure` 字段 → C4100 未引用参数使构建失败（旧二进制仍绿 = 无效验证）；改为 `(void)` 占位保留引用后真正 RED（`release_failure=9` FAIL）→ 恢复 GREEN。
- **验证**：Release 5/5、Debug 全绿（desktop_input 79/14026）；ctest 92/92×2；**真机式运行** `rtsc_server_host --port 3397 --seconds 1` 实际输出 `server_input: malformed_pdu=0 unknown_event=0 release_failure=0`。
- **判据**：`/WX` 下「删字段」类变异会因 C4100 变成编译失败而非测试红——必须构造**可编译**的变异体，否则得到的是假绿。

## 批534：input_lease_denied_count 补齐 + server 端计数器归属定性（2026-11-17）

- **同型缺口**：`RdpServer::input_lease_denied_count()` 与批533 三个计数同属 Server 输入路径层，同样无生产消费者（grep 全仓仅 tests）。`FormatServerInputCounters` 扩为 4 参（+lease_denied），`rtsc_server_host` 收尾行输出。
- **判据复用**：删字段变异再次因 C4100 变编译失败（假绿）；改用 `lease_denied * 0` 保留引用后 RED（`lease_denied=10` FAIL）→ 恢复 GREEN。已第二次独立复现「/WX 下 C4100 吞掉变异」模式。
- **归属定性（重要）**：cliprdr_server/rdpdr_server/rdpsnd_server 的 per-session 对象只被 `src/server/server.cpp` 的匿名命名空间 `RdpSession` 持有（server.cpp:2346/2350/2354），**RdpServer 无任何会话级诊断聚合接口**（server.h 仅 6 个 Server 级计数访问器），因此其约 40 个计数访问器在 host 侧**结构性不可达**，非「可达未接线」。若要可观测须新增 RdpServer 级聚合 API（新设计，登记 plan.md，不在本轮擅自扩接口）。
- **验证**：Release 5/5、Debug 全绿（desktop_input 79/14027）；ctest 92/92×2；真机式运行实测输出 `... release_failure=0 lease_denied=0`。
- **孤儿文件**：根 `server.cpp`(4444B) 未被任何 CMake/vcxproj 目标引用（CMakeLists 指向 `src/server/server.cpp`），但**已被 git 跟踪**（HEAD:server.cpp 同尺寸）→ 属跟踪文件，删除为破坏性操作，仅登记不动手。`.tmp/q262` 已清。

## 批535：GUI 诊断行可测试化（diag_format 模块）+ plan.md 过时条目修正（2026-11-17）

- **缺口**：客户端侧 4 个可达计数无 host 消费者：`cliprdr.monitor_ready_received_count`、`cliprdr.temp_directory_count`（入站 PDU 计数，与已接线的出站 `temp_directory_sent_count` 不同）、`rdpgfx.cache_import_offer_count`（[MS-RDPEGFX] 2.2.2.14）、`rdpgfx.qoe_frame_acknowledge_count`（2.2.2.10，独立于普通 Frame Acknowledge）。
- **方法（消除 UNVERIFIED-变异）**：照 `tools/rtsc_gui/file_trace.cpp` 既有模式，把纯文本装配抽到新模块 `tools/rtsc_gui/diag_format.{h,cpp}`（`FormatClipboardRejectLine`/`FormatRdpgfxDiagLine` + 两个 POD 输入结构），main.cpp 两处 printf 改为薄调用；新测试目标 `rtsc_diag_format_tests`（ctest 92→93）。
- **变异**：两处 `* 0` 变异各自 RED（`monitor_ready_recv=5` / `qoe_frame_ack=16` FAIL）→ 恢复 GREEN。
- **plan.md:3750 事实性修正**：该条所列 display_control layout_count / rdpgfx frame_acknowledge / graphics deleted_encoding_context / cliprdr malformed_pdu+monitor_ready+temp_directory **均已在批531 接线**（gui main.cpp:3666/3672/3785-3787）；真实剩余仅 UdpTransport 4 项（批532 定性为测试夹具）。
- **判据**：GUI printf 无法被套件的测试目标链接（executable + Win32 消息循环），因此任何新增诊断字段要么标 UNVERIFIED-变异，要么抽出纯函数挂测试——后者为本轮采用，已两次复现「纯函数化」优于「标注未验证」。
- **验证**：Release 5/5、Debug 全绿（diag_format 4 tests/17 checks）；ctest **93/93×2**；真机会话实测两行输出含新字段（`monitor_ready_recv=1 temp_dir_recv=0`）。

## 批536：rail/rdpdr/rdpusb 诊断可测试化 + root_invalid 误报缺陷修复（2026-11-17）

- **缺口**：客户端 16 项可达计数无 host 消费者——rdpusb 11（channel_created/add_vchannel/add_device/xfer_in/out/urb_done/urb_no_ack/ioctl/ioctl_done/ioctl_overflow/retract）、rail 4（handshake/handshake_ex/syscommand/sysmenu/get_app_id_resp_ex）、rdpdr 2（smartcard_reject/device_root_invalid）。
- **方法**：沿用批535 的 `diag_format` 模块，新增 `FormatRailDiagLine`/`FormatRdpdrIoDiagLine`/`FormatRdpusbDiagLine`；三处 printf 改薄调用；diag_format 测试 4→8 tests/61 checks。
- **真机发现缺陷（root_invalid 误报）**：打印机重定向默认开启（无 RTSC_REDIRECT_PRINTERS 时置 true），产生 `local_root=""` 的 PRN 设备；`RdpdrClient` 构造函数把「root 空」一律判为无效 → 真机会话恒报 `root_invalid=1`。串口/打印机走各自 backend（IsSerialDevice 分支 / printer 分支），`MapRemotePath` 仅服务 kDrive。
- **修复**：构造函数 root 校验限定 `device.type == DeviceType::kDrive`（src/channel/rdpdr_client.cpp:141-155）；新增两例红证测试（serial/printer 免 root 计 0 且仍被广播；drive 空 root 仍计 1）。
- **变异**：`!=` 反转为 `==` → 3 tests/6 checks RED（含原 fail-closed 用例 `rdpdr_client_create_rejects_missing_local_root` 一并变红，证明修复未削弱驱动校验）→ 恢复 GREEN。
- **判据**：真机诊断值本身就是缺陷探测器——本轮 `root_invalid=1` 直接定位一处分类错误，说明批529-536 的计数器接线具备实际排障收益。
- **验证**：Release 5/5、Debug 全绿（rdpdr 156/1519、diag_format 8/61）；ctest **93/93×2**；真机会话 `root_invalid=0`，rail/rdpdr/rdpusb 三行均输出新字段。

## 批537：root_invalid 误报修复 + 长路径支持 + 工作区垃圾根因清除（2026-11-17）

- **真机缺陷（root_invalid=1）**：`RdpdrClient` 构造函数对所有设备类型执行「local_root 空/非目录即无效」，而串口/打印机走各自 backend（`IsSerialDevice` / printer 分支）、无需 root；打印机重定向默认启用 → 恒报 1。修复：限定 `DeviceType::kDrive`（src/channel/rdpdr_client.cpp:141-155）。
- **同型约束（MAX_PATH）**：修 root_invalid 后暴露第二处缺陷——tests/test_rdpdr_server_io.cpp:429 硬编码 `F:\rtsc\.tmp\q262`（短路径），改用 `MakeTempDir()` 后 temp 根 57 + 文件名 230 = 288 > 260，长名写入静默失败。修复：新增 `HostFileSystem::ExtendPath()`（`\\?\` / `\\?\UNC\` 前缀），应用于 BuildDirectoryEntries 与 Open；测试内直写保留前缀。
- **工作区垃圾根因**：`.tmp/q262` 由上述硬编码测试路径生成且早退/断言失败时不清理；改为系统 temp 后 `.tmp` 不再出现（ctest 后 Test-Path=False）。
- **变异**：`!=`→`==` 使 3 tests/6 checks RED（含原 fail-closed 用例）；ExtendPath 去掉前缀 → 2 checks RED；均恢复 GREEN。
- **判据**：把测试临时目录从仓库内迁到系统 temp 时，必须同时评估 MAX_PATH（Windows）——旧短路径会掩盖真实长度约束；跨类型共用校验必须按类型门控并双向锚定（正常路径 + 失败路径各一例）。
- **验证**：Release 5/5、Debug 全绿（rdpdr 156/1519、rdpdr_server_io 16/419、diag_format 8/61）；ctest **93/93×2**；真机 `root_invalid` 1→0。

## 批538：GUI 诊断文本全部可测试化（收尾）+ plan.md:3793 遗留清零（2026-11-17）

- **范围**：plan.md:3793 所列剩余未测文本行全部移入 diag_format——application sends / input gates / data-plane / outbound-ch / audio / audio rejects / rdpdr announce，共 7 个新格式化函数 + 8 个新用例；diag_format 8→16 tests/95 checks。
- **一致性**：七行输出文本逐字保持重构前格式（真机会话比对），仅装配位置改变；main.cpp 侧改为薄 `printf("%s\n", ...)` 调用。
- **变异**：`dropped_wheel_units*0`、`received ? "no":"yes"`（布尔反向）、`unrouted*0` 三处各自 RED（最后一处使两个用例同时红，证明 true/false 双向断言有效）→ 全部恢复 GREEN。
- **判据强化**：对 bool 字段必须同时断言 true 与 false 两种拼写，只测一侧时把三元表达式两分支写反仍会绿。
- **验证**：Release 5/5、Debug 全绿（diag_format 16/95）；ctest **93/93×2**；真机会话七行文本与原格式逐字一致（fastpath_pdus=328 graphics_applied_ops=1290 renders=19 等）。

## 批539：INPUT_FLAG_UNICODE 门控补齐 + QoE 合规定性（2026-11-17）

- **缺口**：客户端两个 Unicode 发送路径（快/慢）均无服务器能力门控，未声明 `server_supports_unicode()`；而 MOUSEX/MOUSE_RELATIVE/HWHEEL 都已有门控（批524/525）。规范依据 [MS-RDPBCGR] 2.2.7.1.6：INPUT_FLAG_UNICODE「indicates support for Unicode Keyboard Event notifications」，未声明者只能解码扫描码 → TS_UNICODE_KEYBOARD_EVENT 会被当作未知事件码丢弃。
- **改动**：新增 `ConnectionDriver::server_supports_unicode()`（同 mousex/relative 的 override 语义）；两路径加门控 + 新计数 `Client::dropped_unicode_event_count_`；GUI 增 `input gates unicode: dropped_unicode=N` 行。
- **QoE 定性（plan.md:3704 清零）**：TS_FP_QOETIMESTAMP_EVENT 规范明文「MUST NOT be transmitted to the server if the TS_INPUT_FLAG_QOE_TIMESTAMPS (0x0200) flag was not received」；本客户端从不发送该事件（全仓无 EncodeQoe），因此**合规**；客户端也未在自身 capability set 中声明 0x0200（无需声明，声明仅代表本端支持接收/生成语义）。
- **变异**：快路径 `!` 取反 → 3 checks RED；慢路径 `!` 取反 → 2 checks RED（同一用例两路径各自独立命中）；恢复 GREEN。
- **验证**：Release 5/5、Debug 全绿（client 44 tests/267 checks）；ctest **93/93×2**；真机输出 `input gates unicode: dropped_unicode=0`。
- **判据**：输入通道的能力门控必须逐 lane 对齐规范（扫描码/Unicode/MouseX/Relative/HWheel/QoE），新增 lane 时同步检查其它 lane 是否漏门控——本轮即由「其它 lane 都有、唯独 Unicode 没有」暴露。

## 批540：GUI 剩余计数行纯函数化（pdus / graphics updates / clipboard summary）（2026-11-17）

- **范围**：plan.md:3804 遗留中仍含**计数器装配**的三行——`pdus:`（8 计数）、`graphics updates:`（8 计数成对）、`clipboard:` summary（17 字段含 2 bool），全部移入 diag_format；新增 `FormatPduLine`/`FormatGraphicsUpdateLine`/`FormatClipboardSummaryLine` + 4 用例；diag_format 16→20 tests/126 checks。
- **不变量**：三行输出文本逐字保持重构前格式（真机会话比对：`pdus: fast=328/90 ... ops=1290`、`graphics updates: orders=82(...)`、`clipboard: long_names=yes ... locks=0/0`）。
- **变异**：`slow_nongraphics*0`、`pointer_decode_fail*0`、`resp_ok ? "no":"yes"` 三处 RED（最后一处使两例同红）→ 恢复 GREEN。
- **判据**：bool 字段双向断言（批538）在本轮第二次命中——`resp_ok` 三元反向再次由两个用例同时捕获。
- **验证**：Release 5/5、Debug 全绿（diag_format 20/126）；ctest **93/93×2**；真机三行比对一致。

## 批541：drdynvc 两行纯函数化（批540 判据纠错）（2026-11-17）

- **纠错**：批540 复核时把 `drdynvc: ready=...` 与 `drdynvc: reasm_fail=...` 误判为「状态快照类」；逐字段清点后两行合计含 10+5 个计数字段，属计数装配。
- **改动**：新增 `FormatDvcDiagLine`（drdynvc caps/create/pending + rdpgfx channel/ready/advertise/confirm）与 `FormatDvcFailureLine`（reasm/compressed/refused 五 lane）；main.cpp 两处改薄调用；diag_format 20→23 tests/131 checks。
- **不变量**：真机会话两行文本逐字一致（`drdynvc: ready=0 caps_req=0 ... advertise=0 confirm=0`）。
- **变异**：`refused_close*0` → :372 RED；`rdpgfx_ready ? "0":"1"` 反向 → :358/:364 两例 RED；恢复 GREEN。
- **判据最终形态**：迁移与否只看「该行是否含计数器字段」，不看「输出像不像状态」；含即迁。批538/540/541 连续三轮因这一条反复纠错。
- **验证**：Release 5/5、Debug 全绿（diag_format 23/131）；ctest **93/93×2**；真机两行比对一致。

## 批541b：GUI 计数 printf 清零（终态）（2026-11-17）

- **范围**：按判据机械清点后剩余 3 处单计数 printf——`drdynvc: server_create_req=`、`display-control: layouts=`、`input gates unicode: dropped_unicode=`；新增 `FormatServerCreateLine`/`FormatDisplayControlLine`/`FormatUnicodeGateLine` 与 3 用例；diag_format 23→**26 tests/134 checks**。
- **终检**：`printf("...%..*_count")` 模式全仓零命中——GUI 内已无「格式化串 + 计数」的输出。
- **变异**：三处 `*0` 各 RED（:377/:382/:387）；恢复 GREEN。
- **验证**：Release 5/5、Debug 全绿（diag_format 26/134）；ctest **93/93×2**；真机 `server_create_req=0`、`dropped_unicode=0` 逐字一致。

## 批542：rail 四项服务器侧计数接线（终检捕获）（2026-11-17）

- **终检发现**：以「客户端计数访问器 host 接线」机械清点全仓，发现 `handshake_count`/`handshake_ex_count`/`syscommand_count`/`sysmenu_count`（rail_client.h:159-165，源自 proto/rail.cpp 的 order 类型计数）四项无任何 host 消费者——批536 只接线了 rail 行的其它字段，漏掉这四项。
- **改动**：`RailDiagCounters` 增 4 字段并输出 `handshake=/handshake_ex=/syscommand=/sysmenu=`；main.cpp 传入；测试补断言。diag_format 26 tests/**136 checks**。
- **变异**：`handshake*0` + `syscommand*0` 同变异 → :108/:109 两断言 RED；恢复 GREEN。
- **判据价值**：本轮缺口不是靠「读代码找灵感」，而是靠批529 的计数访问器普查模式机械重跑一次——证明该普查应作为周期性终检而非一次性任务。
- **验证**：Release 5/5、Debug 全绿；ctest **93/93×2**；真机 rail 行含新四字段（桌面会话下全 0，RAIL 未启动）。

## 批543：rail ClientStatus + rdpdr 设备通告五计数接线（终检捕获）（2026-11-17）

- **终检发现**：重跑「计数访问器 × tools/ 消费者」机械普查（159 项），未命中 30 项；逐项定宿主后真缺口 5 项——rail `client_status_count`（[MS-RDPERP] 2.2.2.6 ClientStatus）、rdpdr_client `server_announce`/`device_list_announce`/`device_reply`/`device_remove`（设备通告握手四步，src/channel/rdpdr_client.cpp:453/497/508/294）。
- **改动**：`RailDiagCounters.client_status`、`RdpdrAnnounceCounters` 增 5 字段；main.cpp 两处装配；diag_format 26 tests/**141 checks**。
- **变异**：`client_status*0` + `server_announce*0` + `device_remove*0` → :115/:293/:296 三断言 RED；恢复 GREEN。
- **真机新证据**：`rdpdr announce: ... server_announce=2 client_capability=0 device_list=0`——客户端在 ServerAnnounce 后回 reply+name 并进入 kAwaitClientIdConfirm，服务器停在该阶段，故设备列表从未发送（重定向不生效）。此为协议状态机可观测性缺陷的可见症状，已登记待查。
- **判据**：诊断值异常本身就是缺陷探测器（继批536 root_invalid=1 之后第二次）；新接线字段的首次真机读数必须人工核对语义。

## 批544：重复 ServerAnnounce 序列重置（真机取证发现的规范缺口）（2026-11-17）

- **真机取证**：`rdpdr announce: server_announce=2 client_capability=0 device_list=0`；加临时探针（PROBE543/544，用后已移除）确认服务器在同一 rdpdr 通道连发两次完整 ServerAnnounce（client_id 4→2，各 12B），客户端两次都回 reply(12B)+name(26B) 但服务器均不回应。
- **规范依据**：[MS-RDPEFS] 3.3.5.1.2 Processing a Server Announce Request 原文「If this packet appears after a sequence of other packets, it is a signal that the server has reconnected to a new session and the whole sequence has been reset. The client MUST treat this packet as the beginning of a new sequence. The client MUST also cancel all outstanding requests and release previous references to all devices.」
- **缺口**：本仓 `OnServerAnnounce` 对重复 announce 只重发 reply/name 并重置 phase，未按规范清理 user_logged_on/device_replies/能力与设备列表计数/已打开句柄。
- **改动**：src/channel/rdpdr_client.cpp OnServerAnnounce 增 `resets_sequence = server_announce_count_ > 0` 分支，重置 7 项状态并关闭全部 fs/serial/printer 句柄（复用 Reset 同型逻辑）；新增 `RdpdrClient::open_file_count()`。
- **测试**：新增 2 用例 `rdpdr_client_repeated_announce_resets_sequence` / `..._releases_device_handles`；rdpdr 157→**158 tests/1535 checks**。
- **变异**：`>0`→`==0` 使第一用例 4 断言 RED；`Close(entry.first)`→`*0` 使第二用例 last_close_id 断言 RED（got 0 want 1）；恢复 GREEN。
- **判据**：协议规范的「MUST 重置」条款必须有对应的可观测状态位与测试；诊断字段首次真机读数异常时先加探针取原始值，再定根因。

## 批545：RdpServer 每会话诊断聚合（修正批534 定性）（2026-11-17）

- **纠错**：批534 把 cliprdr/rdpdr/rdpsnd server 的 ~40 项 per-session 计数定性为「结构性不可达」。本轮复核发现 `RdpServer::Impl::Registry` 持有 `std::vector<std::shared_ptr<RdpSession>>`（src/server/server.cpp:2457 起），`session_count()` 已在 registry 锁内遍历，故 host 侧**可达**。用户选定方案 A（每会话一行聚合行）。
- **设计**：新增 `include/rtsc/server/session_diag.h`（POD `SessionDiagSample` + 三通道计数字段）；`RdpSession::PublishDiag()`（会话线程唯一写者）与 `DiagSnapshot()`（mutable mutex 保护）；`RdpServer::SnapshotSessions()` 在 registry 锁内收集。
- **线程安全**：channel 对象仅在会话线程访问（server.cpp:1096/1848-1854/1879/1915-1921），故用「会话线程发布 + mutex 拷贝」而非 host 直接读。
- **坑（真机暴露）**：首版发布条件复用 `next_clipboard_poll_`，但该字段在 :1161 也被剪贴板 Poll 推进，导致发布被饿死（真机首跑输出 `session 0:` 无通道字段）。改用独立 `next_diag_publish_` 后真机输出完整行。
- **工具侧**：`tools/rtsc_server/diag_format.{h,cpp}` + `tests/test_server_diag_format.cpp`；新目标 `rtsc_server_diag_format_tests`（ctest 93→**94**）；`rtsc_server_host` 每 5 s 采样、仅在行变化时打印。
- **变异**：`monitor_ready*0` + `client_announce*0` + `server_formats*0` → :63/:75/:85 三断言 RED；恢复 GREEN（2 tests/23 checks）。
- **真机验证**：本机回环（需客户端加 `--rdp` 走标准 RDP 安全）输出 `session 1: cliprdr(monitor_ready=1 caps=1/0 ...) rdpdr(announce=1 srv_caps=0 ...)`。
- **判据**：定时发布点必须独占自己的 deadline 字段——与既有轮询复用同一变量会被对方的推进饿死；「不可达」定性前必须查持有容器的实际类型（shared_ptr 集合即可达）。

## 批546：session_diag 映射可测化 + rdpdr 握手真机闭环（2026-11-17）

- **遗留消除**：批545 的 `SnapshotSessions()` 无单测（RdpSession 在匿名命名空间）。本轮把 3 个 channel→sample 的字段映射抽为 `src/server/session_diag.cpp` 的 `FillCliprdrCounters`/`FillRdpdrCounters`/`FillRdpsndCounters`，server.cpp 改为调用它们（消除 40 行重复映射）。
- **测试**：新增 `session_diag_mapping_reads_each_channel_counter`，用真实 `CliprdrServer`/`RdpdrServer`/`RdpsndServer` 对象驱动（Start() 后读计数），断言映射字段 == 各自访问器；server_diag_format 2→**3 tests/34 checks**。
- **变异**：`monitor_ready_count()*0` → :118/:123 两断言 RED；恢复 GREEN。
- **真机新证据（重要）**：本地回环输出 `rdpdr(announce=1 srv_caps=1 client_announce=1 name=1 confirm=1 caps=1 list=1 reply=2 ...)`——**rdpdr 服务端握手完整走通**。这证明批544 修复的客户端序列重置正确；此前真机 `server_caps=0` 是「服务器未收到客户端能力」的客户端侧问题，与本仓 rdpdr server 无关。
- **判据**：把「字段映射」抽成独立编译单元才能在匿名类之外做变异测试；映射测试必须驱动真实对象（Start() 改变计数），否则全零快照也能过。

## 批547：输入延迟根因修复（Windows 计时器粒度）（2026-11-17）

- **用户报告**：真机一动就明显卡，mstsc 无此问题。
- **真机量化**：`fps: 64 loop, ... (15.6 ms/frame; render 0.30 ms present 0.45 ms)`——渲染只占 0.3ms，瓶颈是每轮循环固定 15.6ms。
- **根因**：`src/net/winsock_transport.cpp:41-44` 的 `select()` 请求 `kReadTimeoutMs=2`，但 Windows 把 select 超时量化到系统计时器 tick（默认 64Hz = 15.6ms），故实际等待 15.6ms。输入在同一循环里转发 → 每次按键/移动最多迟到 15.6ms。mstsc 的做法是 `timeBeginPeriod(1)`。
- **改动**：新增 `rtsc::util::ScopedHighResolutionTimer`（include/rtsc/util/timer_resolution.h + src/util/timer_resolution.cpp）：Windows 用 `timeGetDevCaps`/`timeBeginPeriod`/`timeEndPeriod`，引用计数支持嵌套作用域；POSIX 直接记录 period。GUI `main()` 首行持有 1ms 作用域。CMake 给 rtsc_util 加 winmm。
- **效果（真机）**：`fps: 415 loop (2.4 ms/frame)`——循环速率 64→415/s，输入延迟上限 15.6ms→2.4ms。
- **测试**：`rtsc_timer_resolution_tests` 3 tests/5 checks（period 报告 / 析构恢复 / 嵌套作用域）；ctest 94→**95**。
- **变异**：Windows 析构分支删除 `g_period_ms.store(0)` → :35 `TimerResolutionPeriodMs() != 1u` RED；恢复 GREEN。（首轮变异改到了 POSIX 分支，Windows 不走该支，故不变红——变异必须确认目标分支被编译。）
- **用户三点核对**：双缓冲已有（CreateDIBSection + BitBlt，window_win32.cpp:647-671）；脏区裁剪已有（ps.rcPaint + dirty_region）；「渐变」是我自测 --test-pattern 窗口污染，非渲染缺陷。
- **教训**：性能问题必须先量化到「render vs 等待」，否则会误改渲染路径；Windows 上任何 ms 级超时都必须先确认计时器粒度。

## 批548：同型排查——rtsc_server_host 也需高精度计时器（2026-11-17）

- **C9 同型排查**：批547 只给 GUI 加了 `ScopedHighResolutionTimer`；服务端 `RdpSession::ReadFrame`（src/server/server.cpp:1095）同样调用 `transport_->Read()`（2ms 超时），同样被 Windows tick 量化，而桌面刷新/通道泵就在同一循环里 → 数据包处理也迟到一个 tick。
- **改动**：tools/rtsc_server/main.cpp:347-357 在 main() 首行持有 1ms 作用域（与 GUI 同型）。
- **真机效果（回环）**：`fps: 1046 loop (1.0 ms/frame)`、`732 loop (1.4 ms)`、`565 loop (1.8 ms)`——此前 GUI 侧 2.4ms。
- **验证**：Release/Debug 0 error 0 warning；ctest **95/95×2**；真机回环会话正常（session 1 输出完整）。
- **判据**：一处缺失（计时器粒度）必查全部同类宿主——GUI 与 server 共用同一 Transport，两处都必须提升计时器；只改一处等于半修。

## 批549：计时器宿主全覆盖 + 防回归扫描测试（2026-11-17）

- **C9 第二轮同型排查**：枚举全部 `int main()` 入口（gui/server/connect/bench/probe/crashtest）与实际 `Transport::Read` 调用点 → 只有 gui、server、connect 走 Transport；bench/probe 不建 Transport，bench 还必须保持系统默认计时器（性能基准不得被改写）。
- **改动**：tools/rtsc_connect/main.cpp:57-58 加 1ms 作用域（此前遗漏）；CMakeLists.txt 给 `rtsc_timer_resolution_tests` 传 `RTSC_SOURCE_DIR`。
- **新测试**：`timer_resolution_every_transport_read_host_raises_it` 扫描三个宿主的 main.cpp 是否含 `ScopedHighResolutionTimer high_resolution_timer(1)`；timer_resolution 3→**4 tests/11 checks**。
- **变异**：删除 connect 的计时器行 → :85 `raises` RED 并打印「tools/rtsc_connect/main.cpp has no 1 ms timer scope」；恢复 GREEN。
- **验证**：Release/Debug 0 error 0 warning；ctest **95/95×2**。
- **判据**：防护「某入口漏加全局设置」这类缺陷，最可靠的不是逐个手查，而是源文件扫描测试 + 明确豁免名单（bench 因测量语义必须豁免）。

## 批550：SnapshotSessions 多会话并发覆盖（2026-11-17）

- **遗留消除**：批545-549 一直挂着的「`SnapshotSessions()` 多会话并发无覆盖」已消除。
- **新测试** `server_multisession_diag_snapshot_covers_each_session`（tests/test_server_multisession.cpp）：3 个真实回环客户端并发握手，宿主线程反复采样，断言四件事——空服务器聚合为空、每会话一行且 session_id 非零互异、has_cliprdr/has_rdpdr 为真而 has_rdpsnd 为假（未配音频工厂）、断连后聚合复归空。
- **锁序论证**：SnapshotSessions 持 registry->mu 再取各会话 diag_mutex_；PublishDiag 只取自己的 diag_mutex_，不反向取 registry->mu → 无环。
- **变异**：src/server/server.cpp:880 `session_id_ * 0u` → :692/:694 六条断言 RED；恢复 GREEN。
- **验证**：Release/Debug 0 error 0 warning；ctest **95/95×2**；multisession 7→**8 tests/231 checks**。
- **重大陷阱（必记）**：`Copy-Item` 还原文件会保留**旧时间戳**，MSBuild 增量构建据此跳过重编，于是「恢复后测试仍红」——这不是测试问题而是构建未重编的假绿/假红。变异前后必须 `(Get-Item <file>).LastWriteTime=Get-Date` 或确认链接产物时间戳已更新。

## 批551：rdpsnd 真机读数遗留消除 + window_mappings 接线（2026-11-17）

- **遗留 A 已消除**：rdpsnd 分段真机读数恒为 0 的根因是回环没开音频源。`rtsc_server_host --audio sine` 早就存在（tools/rtsc_server/main.cpp:449-452），此前一直没用。真机回环（GUI `--seconds 14`）得到 `rdpsnd(formats=1/1 training=1/1 wave2=8 wave_confirm=7 qm=1/0 close=0 out_of_order=0 malformed=0)`——分段读数已被证实可达。
- **顺带确认**：同一次会话的 cliprdr 计数也在持续增长（local_lists=13 data_req=12 resp=1/13 temp_dir=1），rdpdr 握手完整（srv_caps=1 client_announce=1 confirm=1 caps=1 list=1 reply=2）。
- **遗留 B 已消除（接线）**：机械普查 160 个 `*count() const` 访问器，生产代码零消费 9 项；逐项定性后只有 `window_mapping_count`（`Graphics::window_mappings_`，[MS-RDPEGFX] 3.3.1.15 Surface to Window Mapping）是真缺口，其余 8 项为批532 已定性的测试夹具/内部状态。
- **改动**：`RdpgfxDiagCounters.window_mappings`（size_t）+ `FormatRdpgfxDiagLine` 追加 ` window_mappings=`；main.cpp:3714 传入 `client.graphics().window_mapping_count()`。
- **测试**：`diag_rdpgfx_line_reports_window_mappings`（非零值 + 零值都必须打印）；diag_format 26→**27 tests/143 checks**。
- **变异**：`c.window_mappings * 0` → :82 RED；恢复 GREEN。
- **验证**：Release/Debug 0 error 0 warning；ctest **95/95×2**；真机 rdpgfx 行含 `window_mappings=0`。
- **判据**：诊断字段的「零消费」普查必须逐项定性宿主，不能只看计数；ADM 元素类状态（映射表）只能靠聚合计数暴露。

## 批552：DELETE_SURFACE 遗留映射清理（RDPGFX ADM 一致性）（2026-11-17）

- **缺陷**：`ApplyRdpGfxDeleteSurface`（src/client/graphics.cpp:1488）只删 Offscreen Surface 表项，**不清理** Surface to Output Mapping（3.3.1.8，`output_mapping_`）与 Surface to Window Mapping（3.3.1.15，`window_mappings_`）。这两个 ADM 元素都以 surfaceId 为键，surface 删除后成为指向已销毁 id 的悬垂映射。
- **后果**：微软 WindowsProtocolTestSuites 的 RDPEGFX 负向用例正是「删除 surface → 复用同 id 再创建」；悬垂映射会让被销毁 surface 的输出原点/窗口几何套到新建的 surface 上。
- **规范依据**：[MS-RDPEGFX] 3.3.1.8 / 3.3.1.15 与 3.3.5.10（DELETE_SURFACE）；测试套件 `RDPEGFX_SurfaceToScreen_Negative_DeleteInexistentSurface` 与 `PositiveTest_ReuseSurfaceId`。
- **改动**：删除后 `window_mappings_` 用 `remove_if` 清掉同名项；`output_mapping_` 命中则复位为默认（回落到主表面 id 0）。`return` 改 `break`，因为后续清理必须执行。
- **测试**：`graphics_delete_surface_clears_both_mappings`（两映射都被清 + 删主表面 id 0 不扰动输出映射）；graphics 102→**103 tests/1198 checks**。
- **变异**：两处清理各加 `&& false` → :2961/:2962 RED（output_surface_id 仍为 5、window_mapping_count 仍为 1）；恢复 GREEN。
- **验证**：Release/Debug 0 error 0 warning；ctest **95/95×2**；真机回环正常（fps 1041/720）。
- **判据**：以 surfaceId 为键的 ADM 元素（输出映射/窗口映射/codec 上下文/缓存槽）在 surface 生命周期终止时必须一并清理；只删「主表」等于制造悬垂键。

## 批553：RDPGFX 写入路径忽略 surfaceId（核心语义缺陷）（2026-11-17）

- **缺陷**：`ApplyRdpGfxWireToSurface`（1 和 2）、`ApplyRdpGfxSolidFill` 三处**完全忽略 `pdu.surface_id`**，像素一律写 `surface_`（主表面）。`offscreen_surfaces_` 只被 CREATE/DELETE/存在性检查使用，从不参与渲染（全仓 `offscreen_surfaces_` 仅 6 处读写，无任何绘制）。
- **规范**：[MS-RDPEGFX] 2.2.2.1「surfaceId … specifies the ID of the **destination surface**」；3.3.5.1「surfaceId MUST identify a valid offscreen surface … the bitmap MUST be copied to **the target surface**」。
- **后果**：服务器把画面画进离屏 surface 时客户端显示空白，却返回成功；分辨率/时间线全部错位。这是 RDPGFX 的核心数据通路错误。
- **改动**：新增 `ResolveRdpGfxTargetSurface(id)`（id 0 → 主表面，其余 → `FindOffscreenSurface`，找不到返回 nullptr）；三处入口先解析再写目标；未知 id 返回 0 拒收，不再静默画主表面。SolidFill 仅主表面时标脏。
- **测试**：新增 `offscreen_pixel()` 测试钩子；2 条新用例断言「像素落到被命名离屏 surface、主表面不被污染、删除后同 id 被拒」和 SolidFill 同型；graphics 103→**105 tests/1214 checks**。
- **旧测试修正（C10 影响范围）**：29 处 `surface_id = 1` 但从未 CREATE 的用例，其断言把「忽略 id 画主表面」固化成期望值；全部改为 `surface_id = 0`（主表面），断言语义不变。
- **变异**：`ResolveRdpGfxTargetSurface` 改为恒返回 `&surface_` → :1313/:1315/:1318/:1325/:1327/:1346/:1348/:1352 八条 RED（2 tests）；恢复 GREEN。
- **验证**：Release/Debug 0 error 0 warning；ctest **95/95×2**；真机回环 fps 1045/725。
- **判据**：协议字段「解析了但没使用」是最高危缺陷形态——编译通过、测试通过、真机连通，唯独语义错。普查字段时必须做「读入 → 使用」双向核对。

## 批554：离屏 surface 合成显示（批553 遗留闭环）（2026-11-17）

- **遗留消除**：批553 修复了「写入落到正确表面」，但 `RenderTo` 只合成 `surface_`，离屏 surface 的画面**永远不上屏**。本轮补上合成。
- **规范**：[MS-RDPEGFX] 3.3.5.15「map the surface … to the point on the Graphics Output Buffer specified by outputOriginX and outputOriginY」；2.2.2.22 的 `targetWidth/targetHeight` 要求缩放到目标尺寸。
- **改动**（src/client/graphics.cpp:1912-1945）：`RenderTo` 在绘制主表面后，若 `output_mapping_.surface_id != 0` 且能找到该离屏 surface，就在 `(vt.x + origin_x, vt.y + origin_y)` 处按 `target_width/height`（0 表示原尺寸）合成，复用 `ScaleSurfaceClipped` 的裁剪逻辑。
- **测试**：2 条新用例——未映射时不显示 / 映射后只在 8×8 放置区内显示 / 切回主表面后再次消失；以及 MAP_SURFACE_TO_SCALED_OUTPUT 的 4→8 放大。graphics 105→**107 tests/1239 checks**。
- **变异**：`if (mapped != nullptr)` 加 `&& output_mapping_.target_width == 1u` → :1393/:1395/:1441/:1443 RED；恢复 GREEN。（前两次变异分别触发 C2220 / C4723 编译失败，第三次才落在可编译且改变行为的判定上。）
- **验证**：Release/Debug 0 error 0 warning；ctest **95/95×2**；真机回环 fps 1052/731/589。
- **判据**：这类「下层写对了但上层不读」的缺陷，必须沿着「写入 → 状态 → 合成 → 输出」全链路逐段验证；只测写入端会得到假绿。

## 批555：映射合成经视图变换（批554 自述不足闭环）（2026-11-17）

- **缺陷**：批554 的合成被 `vt.width == surface_.width()` 限制，只要视图非 1:1（缩放/适应窗口）就整体跳过——被映射的离屏表面在任何非 1:1 缩放下**再次不可见**，与批554 要修的「不可见」症状同型。
- **改动**（src/client/graphics.cpp:1917-1952）：去掉缩放门控；映射的 origin 与目标尺寸一律经 `vt.scale_x/scale_y` 换算到目标坐标（`lround` 取整，最小 1 像素），映射自身缩放由 `mv.scale_x = mv.width / mapped->width()` 表达。
- **测试**：`graphics_renders_mapped_surface_through_a_scaled_view`（16×16 桌面映射右半 8×8 → 2× 缩放到 32×32，断言 (16,0) 起为映射色、(15,0) 与 (0,0) 未被映射）；graphics 107→**108 tests/1249 checks**。
- **变异**：恢复旧门控 `&& vt.width == surface_.width()` → :1480/:1482 两条 RED；恢复 GREEN。
- **验证**：Release/Debug 0 error 0 warning；ctest **95/95×2**；真机回环 fps 1045/727。
- **判据**：新增渲染分支时，「在什么条件下跳过」本身就是一个必须被测试的判定；门控条件写得越窄，越可能把新功能关死在常见场景之外。

## 批556：映射变更不触发重绘（批554/555 遗留闭环）（2026-11-17）

- **缺陷**：`ApplyRdpGfxMapSurfaceToOutput` / `ApplyRdpGfxMapSurfaceToScaledOutput` 只改 `output_mapping_`，**不标脏**。GUI 仅在 `dirty()` 为真时重绘（tools/rtsc_gui/main.cpp:3310），因此映射变化要等下一次无关的更新才会显示；空闲会话上则**永不显示**，屏幕保持旧位置。
- **同类**：`ApplyRdpGfxDeleteSurface` 清掉映射后同样不标脏。
- **改动**：三处各加 `mark_all_dirty()`（映射改变的是「下一帧显示什么」，属于更新流从未触及的像素）。
- **测试**：`graphics_mapping_change_marks_the_pipeline_dirty`（普通映射 / 缩放映射 / 删除映射三路都必须标脏）；`graphics_rejected_mapping_leaves_the_pipeline_clean`（被拒的映射不得标脏）。graphics 108→**110 tests/1258 checks**。
- **变异**：仅移除本次新增的三处 `mark_all_dirty()` → :1510/:1521/:1529/:1546 四条 RED；恢复 GREEN。
- **验证**：Release/Debug 0 error 0 warning；ctest **95/95×2**；真机回环 fps 1042/723。
- **陷阱（重复踩）**：批量删 `mark_all_dirty();` 时用宽松正则误删了两处既有调用（构造函数 :44、coarse-update :435），导致额外 4 条无关测试变红并混淆判断。变异必须按「本次新增行」精确定位，且删后必须核对总数（9 = 6 旧 + 3 新）。

## 批557：AVC 解码失败计数（静默丢帧可观测化）（2026-11-17）

- **缺口定性**：`H264Decoder` 只实现 I/IDR 切片（src/proto/h264.cpp:336），真机 P/B 帧返回 `InvalidField` → `ApplyRdpGfxWireToSurface(WireToSurface2)` 静默 `return 0`，**全仓无任何计数或诊断**。表现是画面冻结，而所有诊断行都健康。
- **客户端能力核对**：默认 capset 广告 `kRdpGfxCapsFlagAvcDisabled`（include/rtsc/channel/rdpgfx_client.h:283），GUI 若 `RTSC_GFX_MINIMAL=1` 只广告 VERSION8；但服务端仍可能发 AVC，故必须有观测手段。
- **改动**：`GraphicsPipeline::avc_decode_fail_count()` + `avc_decode_fail_count_`（include/rtsc/client/graphics.h:335-342/566）；`ApplyRdpGfxWireToSurface` 失败分支自增（src/client/graphics.cpp:1446-1452）；`RdpgfxDiagCounters.avc_decode_fail` 接入诊断行（tools/rtsc_gui/diag_format.h + .cpp + main.cpp:3716）。
- **测试**：`graphics_counts_avc_access_unit_decode_failures`——用**真实会失败的输入**（合法 SPS+PPS + nal type 1 P 切片）断言返回 0 且计数 +1，随后合法 IDR 不增计数；graphics 110→**111 tests/1263 checks**。diag_format 增 2 条断言 → **27 tests/145 checks**。
- **变异**：移除 `++avc_decode_fail_count_` → :3865/:3872 RED；`avc_decode_fail * 0` → :92 RED；均恢复 GREEN。
- **首次红证失败教训**：最初用 8 字节垃圾数据，解码器意外返回 Ok（`0x41` 被当作可接受输入），测试的「失败」假设不成立；改用**真实 P 切片**才构造出正确红证。
- **验证**：Release/Debug 0 error 0 warning；ctest **95/95×2**；真机诊断行含 `avc_decode_fail=0`。
- **判据**：已知能力缺口（未实现的帧类型）虽不修，但**必须在诊断面上可观测**——否则用户只能看到「画面停了」而无法区分传输故障与解码拒绝。

## 批558：RAIL SPI_SETWORKAREA 从未设置（RemoteApp 最大化无处吸附）（2026-11-17）

- **缺陷**：`RailClient::set_work_area()` 全仓**零调用**（GUI 与所有 tools 均无），因此每次 RemoteApp 会话都把 `SPI_SETWORKAREA(0,0,0,0)` 发给服务端。[MS-RDPERP] 2.2.2.4.1：该参数是「未被任务栏遮挡的屏幕区域」，服务端据此决定最大化窗口的尺寸/位置；空矩形等于没有工作区。
- **定位方法**：setter 死角普查（69 个 setter，17 个生产代码从未调用；逐项定性后仅 `set_work_area` / `set_build_number` 属真实缺口，其余为测试钩子或已被 `Start()` 参数覆盖）。
- **改动**：`Client::StartRailChannel` 在启动 RAIL 前用 `driver_.desktop_width/height()`（服务端授予的桌面尺寸）填充工作区；`RailClient` 新增 `work_area_explicit_` 标志，前端显式 `set_work_area()` 永远优先（包含故意的 (0,0)）。
- **测试**：`start_rail_channel_defaults_work_area_to_the_desktop`（默认 = 授予尺寸，非 0）+ `rail_client_status_sends_the_configured_work_area`（显式 1920×1040 优先）；rail_client 26→**27 tests/208 checks**。
- **变异**：默认值改回 `set_work_area(0, 0)` → :1010/:1012/:1013/:1014 四条 RED；恢复 GREEN。
- **验证**：Release/Debug 0 error 0 warning；ctest **95/95×2**；真机回环 fps 1052。
- **判据**：setter 死角普查能发现「能力已实现但无人启用」的静默缺口；这类缺陷编译无警告、测试全能过、真机连通，只有对照规范语义才能发现。

## 批559：SURFCMDS 拒绝路径静默（无测试、无计数）（2026-11-17）

- **缺口**：`ApplySurfaceCommands` 与 `kSurfaceCommands` 分派处共有 **5 条静默丢弃路径**（TS_BITMAP_DATA_EX 头不足 12 字节、压缩头越界、bitmapData 越界、未知 codecID、解码失败；外加 `ParseSurfaceCommands` 整体解析失败），全部是裸 `continue`/`break`，无任何计数。且 `ApplySurfaceCommands` **此前零测试覆盖**。
- **规范**：[MS-RDPBCGR] 2.2.9.2.1——`codecID` 是**客户端分配**的 ID，必须与 Bitmap Codecs Capability Set 中的声明一致；本客户端只声明 NSCodec=0x01（src/proto/capabilities.cpp:767-775）。若服务端改用其他 codecID，客户端无能力解码且形同「桌面静止」。
- **改动**：`GraphicsPipeline::surface_command_reject_count()` + `surface_command_reject_count_`；5 处丢弃路径全部计数（含 `ParseSurfaceCommands` 失败处）；`GraphicsUpdateCounters.surface_command_reject` 接入 `graphics updates:` 行（main.cpp:3585）。
- **测试**：`graphics_surface_commands_count_rejections` 通过**公开入口** `ApplyFastPathOutput` 驱动（`ApplySurfaceCommands` 是 private），覆盖 5 个场景：未知 codecID / dataLength 越界 / 头截断 / 合法 1×1 成功 / Frame Marker 跳过不计数；graphics 111→**112 tests/1276 checks**；diag_format **27 tests/146 checks**。
- **变异**：删除解析失败计数 → 4 条 RED；删除解码失败计数 → 5 条 RED；`surfcmd_reject * 0` → :343 RED；均恢复 GREEN。
- **验证**：Release/Debug 0 error 0 warning；ctest **95/95×2**；真机行 `surfcmd_reject=0`（bitmap=3078）。
- **判据**：`private` 的实现函数若要被测试，应通过公开入口驱动而不是降级可见性；测试构造必须按解析器的真实帧格式（SURFCMDS = type(2)+destRect(8)+TS_BITMAP_DATA_EX，无长度字段）。

## 批560：RemoteFX / ClearCodec 写路径仍忽略 surfaceId（批553 漏项）（2026-11-17）

- **缺口**：批553 修了 WireToSurface1 的 uncompressed/planar 分支、WireToSurface2、SolidFill 三处入口，但 `kCaVideo` 分支下沉到 `ApplyRemoteFxStream`，该函数**硬编码** `surface_.Blit(...)`（原 src/client/graphics.cpp:1846），ClearCodec 分支同处 `surface_.Blit(pixels...)`（原 :1242）。两处都完全忽略 `pdu.surface_id`。这是同一缺陷的**第四、第五个写入点**，批553 的 C9 同型排查未覆盖到「被下沉函数接管」的路径。
- **表现**：离屏 surface 收到零像素而主表面被污染；`ApplyRdpGfxWireToSurface` 返回 1（报成功），所以所有计数与返回值都健康。
- **修复**：`ApplyRemoteFxStream(data, size, dest, ui::Surface* target)` 增加 target 参数（+ nullptr 防御），调用点传已解析的 `target`；ClearCodec 分支 `surface_.Blit` → `target->Blit`。
- **测试**：新增 `graphics_remotefx_targets_the_named_offscreen_surface`、`graphics_remotefx_rejects_an_unknown_surface`、`graphics_clearcodec_targets_the_named_offscreen_surface`；抽 helper `RfxTileStream()`（约 140 行 TS_RFX 帧构造）避免重复。graphics 112→**115 tests/1294 checks**。
- **变异**：RemoteFX 改回 `surface_` → 4 红；ClearCodec 改回 `surface_` → 3 红；均恢复绿。
- **验证**：Release/Debug 0 error 0 warning；ctest **95/95×2**；真机回环正常，无残留进程。
- **判据**：C9 同型排查必须追入**被委托的下沉函数**——只看调用点会漏掉真正写像素的那一行。


## 批561：SolidFill 对映射中的离屏表面不标脏（唯一带门控的写路径）（2026-11-17）

- **缺口**：`ApplyRdpGfxSolidFill` 是**唯一**在标脏前加门控的写路径——`if (target == &surface_) MarkSurfaceRectDirty(...)`（原 src/client/graphics.cpp:1498）。其余所有写路径（WireToSurface 各分支、SurfaceToSurface、CacheToSurface、SurfaceToCache、ClearCodec、RemoteFX、AVC）都**无条件**标脏。GUI 只在 `dirty()` 为真时重绘（tools/rtsc_gui/main.cpp:3310），因此 SOLID_FILL 写入「当前映射到 output 的离屏表面」时永不重绘，画面停在旧内容，直到某个无关更新强制重绘。
- **规范**：[MS-RDPEGFX] 2.2.2.12 / 3.3.5.4 —— SOLID_FILL 的目标就是 surfaceId 命名的表面，写完后它才是 output 的内容（当它被映射时）。
- **修复**：门控改为 `target == &surface_ || output_mapping_.surface_id == pdu.surface_id`。两个条件都不满足时（写的是未被映射的离屏表面）不标脏——避免不必要的全帧重绘。
- **测试**：`graphics_solid_fill_on_the_mapped_surface_marks_the_pipeline_dirty`（映射中→必须标脏）+ `graphics_solid_fill_on_an_unmapped_surface_keeps_the_pipeline_clean`（未映射→禁止标脏）。graphics 115→**117 tests/1299 checks**。
- **变异**：门控退回 `target == &surface_` → :1974 RED；无条件标脏 → :1994 RED（**反向断言**，证明两条用例都有区分力）；均恢复绿。
- **C9 同型排查**：逐条核对 SurfaceToSurface/CacheToSurface/WireToSurface 全部写路径，确认只有 SolidFill 有该门控，其余均无条件标脏（多标脏只是多绘一帧，不会漏绘）。
- **验证**：Release/Debug 0 error 0 warning；ctest **95/95×2**；真机回环 `bitmap=3078` 正常，无残留进程。
- **判据**：同一语义（写入→需要重绘）在多个写路径上必须**同一个判定形态**；出现「只有一条路径带门控」就是可疑信号，必须逐条核对而不是假定一致。

## 批562：脏区坐标系与映射原点不一致（映射表面永不重绘）（2026-11-17）

- **缺口**：`dirty_region_` 被 GUI 直接当作 **output buffer 坐标** 使用（tools/rtsc_gui/main.cpp:3323 → `RenderTo(dst, dirty)` → `ScaleSurfaceClipped(*mapped, dst, mv, cx0, cy0, cx1, cy1)`），但 `MarkSurfaceRectDirty` 记录的是**被写表面自身坐标**。主表面两者重合；离屏表面不重合——MAP_SURFACE_TO_OUTPUT 把它的 (0,0) 搬到 `(origin_x, origin_y)`。于是映射到 (8,8) 的表面在 (0,0) 填充时，dirty 被记录在 (0,0)，`RenderTo` 的裁剪区起点在 (8,8)，两者不相交 → 该表面**永远不重绘**（除非别处触发全量重绘）。
- **修复**：新增 `MarkOffscreenRectDirty(surface_id,x,y,w,h)`（换算 origin + 映射门控）与 `MarkTargetRectDirty(target,...)`（按 target 指针反查 id，主表面走旧路径）；**13 处**原 `MarkSurfaceRectDirty` 调用点全部改走 `MarkTargetRectDirty`。id 由指针反查而非调用方传入，消除「调用方给错 id」的可能。
- **测试**：`graphics_mapped_surface_fill_dirties_the_pixels_the_output_shows`（映射 origin (8,8) + 通过 `RenderTo(out, d)` 反查像素真实落到 (8,8)）；`graphics_surface_to_surface_dirties_only_the_mapped_destination`；`graphics_cache_to_surface_dirties_only_the_mapped_destination`。graphics 117→**120 tests/1328 checks**。
- **变异**：origin 换 0 → 6 条 RED；映射门控删掉 → SurfaceToSurface/CacheToSurface 两条 `!g.dirty()` RED（**第一轮该变异存活**，因 SolidFill 自带同样的门控；补两条无自带门控的路径用例后才杀死）。
- **验证**：Release/Debug 0 error 0 warning；ctest **95/95×2**；真机回环 522.2fps。
- **判据**：跨模块传递的矩形/坐标必须有**唯一约定空间**并在文档里写明；两个空间在一种情形下恰好重合（主表面原点为 0）时，缺陷只会在另一种情形（映射原点非 0）暴露——必须专门为「两者不重合」的情形写用例。变异存活时要先查「是否有同语义的第二道门控掩盖了它」，再决定是补测试还是删冗余门控。

## 批563：缩放映射的脏区未按 target 比例换算（只画左上一半）（2026-11-17）

- **缺口**：`MarkOffscreenRectDirty` 只做 `+ origin`，忽略 scaled mapping 的缩放比。`RDPGFX_MAP_SURFACE_TO_SCALED_OUTPUT`（[MS-RDPEGFX] 2.2.2.22）把 surface 拉伸到 `target_width x target_height`，所以 surface 局部 (x,y) 在屏幕上是 `origin + x * target_w / surface_w`。4x4 surface 映射到 8x8 target 时，局部 (0,0)-(2,2) 占屏幕 (2,2)-(6,6)，而脏区只报 (2,2)-(4,4)：`RenderTo` 把合成裁剪到脏区，右下半永远不画。
- **修复**：`MarkOffscreenRectDirty` 内查映射表面，按 `target/surface` 求 sx/sy；起点用 `floor`、终点用 `ceil`（向外取整，宁可多绘一像素也不能漏），再由 output buffer 尺寸裁剪。
- **测试**：`graphics_scaled_mapping_dirty_covers_the_scaled_rectangle`（2x 整数缩放，经 `RenderTo(out,d)` 反查 (5,5) 像素）+ `graphics_scaled_mapping_dirty_rounds_the_far_edge_outward`（5x5→8x8 非整数 1.6x，`ceil(4.8)=5`）。graphics 120→**122 tests/1344 checks**。
- **变异**：sx/sy 恒 1 → 3 条 RED；`ceil`→`floor` → **首轮 SURVIVED**（整数倍缩放下 floor==ceil），补非整数缩放的用例后才 3 条 RED。
- **验证**：Release/Debug 0 error 0 warning；ctest **95/95×2**；真机回环 530.0fps。
- **判据**：向外取整（起点 floor、终点 ceil）是脏区计算的唯一安全方向；整数倍的测试无法区分 floor/ceil，**必须用非整数比例**才能验证取整方向。

## 批564：RenderMonitorTo 不合成映射表面（多显示器会话映射全瞎）（2026-11-17）

- **缺口**：`RenderMonitorTo`（两个重载）只 `memcpy` 虚拟桌面到窗口，**完全不看 `output_mapping_`**。`RenderTo` 会合成（batch554-563 六轮都在修这条路径），但 GUI 在多显示器布局下走的是 `RenderMonitorTo`（tools/rtsc_gui/main.cpp:3327），于是「服务端画到离屏表面再映射到输出」的会话在多屏下**整屏空白**——主表面从未被该服务端绘制。
- **修复**：抽出 `CompositeMappedSurface(dst, monitor_x, monitor_y)`（把映射的 origin 从 output buffer 坐标换算到该显示器的局部坐标，复用 `ScaleSurfaceClipped`），两个重载都在 memcpy 之后、光标绘制之前调用。
- **测试**：`multimon_render_composites_the_mapped_surface`（dirty 版）+ `multimon_full_render_composites_the_mapped_surface`（无 dirty 版）。multimon 31→**33 tests/142 checks**。
- **变异**：从无 dirty 版删调用 → **首轮 SURVIVED**（只有 dirty 版有测试）；补 full 版用例后 3 红。从 dirty 版删调用 → 2 红。
- **验证**：Release/Debug 0 error 0 warning；ctest **95/95×2**；真机回环 750.3fps。
- **判据**：同一渲染语义存在**多个入口**（RenderTo / RenderMonitorTo × 有/无 dirty）时，每个入口都需要自己的用例；只测其中一个入口时，其它入口的变异必然存活。

## 批565：dst_dirty 不含映射合成范围（宿主漏刷新）（2026-11-17）

- **缺口**：批564 让 `RenderMonitorTo` 合成映射表面后，`dst_dirty` 仍只报 memcpy 的那一条带（原 :212 `Rect{lx0,ly0,lx1,ly1}`）。GUI 的 `PresentRect(local…)`（tools/rtsc_gui/main.cpp:3331）只刷新这一块，而合成实际画了整个映射矩形——映射区域落在 memcpy 带之外的部分**永不呈现**。
- **修复**：`CompositeMappedSurface` 增加 `Rect* out_rect` 输出参数（按 `ScaleSurfaceClipped` 同样的裁剪规则回报实际绘制区）；dirty 版 `dst_dirty = Rect::Union(memcpy带, composite_rect)`。全屏版传 `nullptr`（它不需要子矩形回报）。
- **测试**：`multimon_dirty_render_reports_the_composite_extent`——dirty 只覆盖 x0..1，映射填 0..4，断言 `local.right/bottom >= 4`。multimon 33→**34 tests/147 checks**。
- **变异**：移除 Union（退回只报 memcpy 带）→ :736 一条 RED。另试「out_rect 恒报全屏」，因 `x0/y1` 变为未使用触发 C2220（/WX 拦截，非有效变异），已放弃该形态。
- **验证**：Release/Debug 0 error 0 warning；ctest **95/95×2**；真机回环 759.2fps。
- **判据**：「按子矩形呈现」的宿主调用必须回报**本次调用实际改动的全部范围**（各来源区间的并集），而不是入参脏区或单一来源的范围；新增绘制来源时必须同步扩大回报范围。

## 批566/567：多屏映射的缩放覆盖 + 断言弱化（`>=` 掩盖过宽回报）（2026-11-17）

- **批566**：`CompositeMappedSurface` 自己构造 `ViewTransform`（独立于 `RenderTo`），所以缩放比必须在这条路径上单独成立。补 `multimon_render_scales_a_scaled_mapping`（8x8 surface → 4x4 target 的 2x 缩小映射 + 右显示器非零 origin），**首次运行即绿**——这是覆盖缺口补齐，不是缺陷修复。
- **批567 真缺陷**：`multimon_dirty_render_reports_the_composite_extent` 用 `local.right >= 4` / `local.bottom >= 4`，只能拒绝**过小**的回报，无法拒绝**过大**的回报。过大意味着宿主重绘未变像素（浪费带宽/闪烁）。改为 4 条 `CHECK_EQ` 精确断言。
- **关键发现（变异 §）**：在「映射矩形填满整个显示器」的用例里，`x0-1` / `x1+1` / `y1-1` 三种 ±1 变异**全部 SURVIVED**——因为 `max(..,0)` / `min(..,dst.width())` 把它们夹回原值。改用**内部分布**的映射（2x2 surface 映射到虚拟 (2,1)）后，`x1-1` 立刻被抓住（2 条 RED）。
- **测试**：`multimon_render_scales_a_scaled_mapping` + `multimon_dirty_render_reports_an_interior_mapping_exactly`。multimon 34→**36 tests/167 checks**。
- **验证**：Release/Debug 0 error 0 warning；ctest **95/95×2**；真机回环 761.7fps。
- **判据**：① 断言「必须覆盖 X」时必须同时断言「不得超出 X」，否则过宽/过窄只能抓一半；② 边界值用例必须让被测边界**可达**（不能被 clamp 吃掉），否则 ±1 变异全部等价。

## 批568/569：y 方向边界精确性（补覆盖 + 发现断言几何盲区）（2026-11-17）

- **批568**：`multimon_dirty_render_reports_a_vertical_band_exactly`——dirty 带为 y 0..1，映射在 (1,1)-(3,3)，使 `y1` 由映射单独决定。首跑即绿；`y1 - 1` 变异 → :828 RED。**y 底边终于有有效变异证据**。
- **批569**：`multimon_dirty_render_reports_the_mapping_top_edge`——dirty 带放在映射**下方**（y 3..4），使并集顶边只能来自映射。首跑即绿；`y0 + 1` 变异 → :867 RED。
- **关键教训**：`y0` 变异连续存活两轮，原因都是**用例几何**：只有当 dirty 带严格位于映射上方/下方时，映射的对应边才成为并集的边；若 dirty 带覆盖该边或与之相邻，memcpy 会提供同样的边界值，变异等价。
- **测试**：multimon 36→**38 tests/181 checks**。
- **验证**：Release/Debug 0 error 0 warning；ctest **95/95×2**；真机回环 758.5fps。
- **判据**：验证「A 与 B 的并集」中某条边来自 A 时，用例必须让 B **完全不含**该边——否则 B 会提供相同值，变异不可见。这是批563（整除）、批567（clamp）、本轮（边缘重合）三种「变异等价」的第三种成因，根因统一为：**测试输入未让被测判定成为唯一决定因素**。


## RDPGFX 表面/映射不变量（批570-580 提炼，逐批明细见 plan.md / process.md）

- **可表示性必须在入口拒绝，不得依赖下游钳制**：ui::Surface 会把超预算尺寸钳成 0x0，且仍接受后续写入并 return 1，服务端以为帧已送达。CREATE_SURFACE / RESIZE / SET_MONITOR_LAYOUT / MAP_SURFACE_TO_SCALED_OUTPUT 统一用 uint64(w)*uint64(h) <= kMaxSurfacePixels (8192^2)。
- **有界性校验必须同时断言边界值被接受**：8192x8192 必须通过、8193x8192 必须拒绝。缺边界断言时 > -> >= 变异测不出来（574/576/580 三次撞同一坑）。
- **按对端尺寸分配内存的路径必须单独校验**：resample.cpp 的 BuildAxis(dn) 按目标像素数分配 start/count/uniform_first/taps 四张表，而 target_width/height 是无界 uint32。校验放 PDU 入口，不放 resampler 内部。
- **窄类型运算前先校验原始区间**：uint16_t w = right - left 在差值为 65535 时回绕成 1，恰好绕过全部长度检查并"成功"写入零像素。校验用原始 uint16 比较（right < left || bottom < top），不得用减法结果。
- **一个对象的所有者表必须在同一事件里全清/全改**：CREATE 拒绝、DELETE_SURFACE、MAP 覆盖都涉及 offscreen_surfaces_ + output_mapping_ + window_mappings_；漏一张就留下孤儿映射（575）。删除/替换路径必须枚举该对象被引用的全部容器。
- **任何改变可见内容的操作必须标脏，且标脏必须带映射门控**：同 id 重建表面、映射变更、RESET。门控用 output_mapping_.surface_id == pdu.surface_id，否则未映射表面会把全屏刷脏。
- **脏区坐标是 output buffer 坐标**：离屏表面写入必须经 origin + 缩放比例换算，起点 floor、终点 ceil 向外取整。
- **谓词与消费者必须同一判据**：MonitorLayoutRepresentable（GUI 建窗）与 set_monitor_layout（管线丢弃）曾用两套阈值，导致窗口与画面永久不一致。
- **重置语义 = 回到构造态**：clearcodec_seq_ 构造态是 kNoClearCodecSeq = 0xFF（接受任意首 seq），RESET 必须回到 0xFF 而非 0（571 自我纠错）。验证方式是"构造态接受 X，RESET 后也接受 X"，不是"拒绝"。

**构建与变异陷阱（两次造成假绿/假红）**：
- Copy-Item 恢复基线会保留旧 LastWriteTime，MSBuild 增量判定跳过重编译，EXIT=0 被误读为已重建。恢复后必须显式更新源文件 LastWriteTime 或删对应 .obj，并核对 obj/exe 时间晚于源文件。
- PowerShell .Replace 会误命中共有前缀（uint64_t>）。变异必须用完整多行 old-string + [regex]::Matches().Count -eq 1 断言 + 替换后反向 grep 变异串恰好 1 处；BUILD_EXIT 必须为 0 才可读取红证。
- 红证必须确认「未修复代码上红」且「红的原因是目标缺陷」，不能是被别的检查顺手挡住（577 首版 {8,0,4,4} 在未修复代码上就是绿的）。

## 批580-589 结论压缩（2026-11-17；原文备份 .opencode/backups/memory-seg-580-589.txt）

- 判据已并入上方「RDPGFX 表面/映射不变量」与下方「H.264 与位图解码不变式」：像素预算（alpha/raw/ClearCodec 残差）、边界双向断言、被校验数据自为基准不可信（三段和）、uint16 窄化计数、output_origin 上界、width*height 乘积不能代替逐轴、裁剪越界、色度索引转置、解码器状态值必须精确断言。

## H.264 与位图解码不变式（批586-594 合并，2026-11-17）

**像素预算（每一条分配路径都必须有）**
- ClearCodec 残差层按 `dest_rect` 分配 `pixels(w*h*4)`，dest_rect 是四个 uint16 → 65535² ，唯一面积检查只覆盖 GLYPH_INDEX（1024 像素）。残差流无上限 → 几个 PDU 字节可要 256 MiB～17 GiB。修复 `graphics.cpp:1026-1033`。
- `DecodeRawBitmap` 与 `DecodeRleBitmap` 同签名同用途，RLE 有 `kMaxBitmapPixels` 校验（bitmap.cpp:185），raw 没有。raw 的长度检查只证明"载荷与声明尺寸自洽"，不证明尺寸本身在预算内。修复 `bitmap.cpp:127-129`。
- 判据必须**放在长度检查之前**，否则超预算 PDU 会先撞 `NeedMoreData`，错误码无法区分"尺寸非法"与"载荷不足"。

**边界基准必须可信（"上界由被校验数据自身定义"）**
- ClearCodec 三计数 residual/bands/subcodec 首尾相接于 bitmapData。只有 residual 做了 `at + residual_bytes <= length`；bands/subcodec 直接 `seg_end = seg + n`，于是循环内每条 `seg + k > seg_end` 都被自造上界满足，解码器读到 PDU 之外。修复：一次校验三段之和（`graphics.cpp:1017-1029`）。

**窄化计数（协议字段 → 内部计数）**
- RLEX 子编解码器 `sub_pixels`/`painted_sub` 是 uint16 → >256×256 子矩形必截断：65536→0（整层丢弃仍报成功）、90000→24464（短流被当作铺满）。修复：全部提升 uint32（`graphics.cpp:1342-1344`）。

**H.264 语法层（每条都有规范条文）**
- `ReadSe()` 符号极性：`[H.264] 9.1.1` 表 9-3 与闭式 `(-1)^(codeNum+1)*Ceil(codeNum/2)` 规定**奇数 codeNum 为正**（1→+1, 2→-1）。原实现偶数取正，令所有 se(v)（slice_qp_delta / pic_init_qp_minus26 / pic_init_qs_minus26 / chroma_qp_index_offset / 两个 deblocking offset）符号全反。修复 `h264.cpp:92`。
- QP 范围：`SliceQPY = 26 + pic_init_qp_minus26 + slice_qp_delta ∈ 0..51`（7.4.3）。只看 slice 级 delta 不够（25+25 两项各自合法仍可越界 76）；`qp-1` 作为 `int16 << shift` 的左移量，shift≥32 即 UB。修复：slice 级 `-26..25`（`:307`,`:636`）＋总 QP 再检一次（`:395-396`）。
- `qp` 必须含 PPS 项。原 `qp = 26 + sh.slice_qp_delta` 丢弃了 `pps.pic_init_qp_minus26`（该字段一直被解析），整幅系数按错倍数反量化。
- SPS 尺寸派生：`pic_*_in_mbs_minus1` 是 ue(v) 无界，`(minus1+1)*16` 在 uint32 回绕。`0xFFFFFFFF` → `mb_w=0` → `w=0` → 面积检查 `0*h=0` **通过**，返回零宽"合法"帧。修复：64 位计算 + `0x0FFFFFFF` 上界（`:211-232`）。上界只防溢出，**不得**顺手引入单轴 8192 限制（面积预算才是项目约束；8208×64 合法）。
- `first_mb_in_slice` 只解析不使用：非零表示多 slice，解码器却从 (0,0) 重画并报 Ok。修复：非零即拒（`:297`,`:646`）。
- `slice_type` 与 `idr_pic_id`：Table 7-6 中 I 的编码是 **2 和 7**，5 是 P、6 是 B；原实现接受 5/7 拒绝 2 → P 图画被当帧内解出并报成功。`idr_pic_id` 是否存在由 **NAL type==5** 决定，不是 slice_type。修复：两入口加 `bool idr_nal` 参数，判定改 `!= 2 && != 7`（`:390`）。

**工程方法（本地反复验证出的）**
- "解析了但没用"是最隐蔽的一类缺陷：不崩溃、不越界，只是**静默错画 + 返回成功**。检测法：对结构体字段做全仓读取计数，有写无读即可疑。
- 不支持的多 slice / P / B 语义必须**拒绝**而非接受后错解；判据是"下游是否产生错误可观测结果且报告成功"。
- 红证要"成对"：应拒的 + 应接受的边界同时成立，才能排除"简单收紧/放宽条件也能通过"。
- 真机回环全程：440 左右 fps，1310708 non-black，surfcmd_reject=0（`channel_data=0`，协议效果仍只有单元级证据）。

## 批595 结论（2026-11-17）

- **4:4:4 chroma_format_idc 被接受，但解码器按 4:2:0 布局重建**。[ITU-T H.264] 6.2：4:4:4 的色度平面是全分辨率、每个宏块含两个 8x8 色度块。实际代码：
  - 色度重建网格固定为 `cmbx = mb_x * 8`、`cmy = mb_y * 8`（`src/proto/h264.cpp:520-521`），而 `chroma_width = width`（4:4:4 分支，`:404`）——只覆盖左上 1/4；
  - `Yuv420ToRgba` 用 4:2:0 的 `(y/2)*(w/2)` 索引读回（`:836` 附近），stride 与平面尺寸不匹配。
  结果：4:4:4 流被接受、帧被报告为成功，但色度只有左上四分之一正确。这正是本仓一路在修的"静默错画 + 返回成功"。
- 修复：`src/proto/h264.cpp:168-178` 在 4:4:4 分支内无条件 `return Status::InvalidField`（保留 `separate_colour_plane_flag` 的读取以维持位流推进语义），与既有的 4:2:2 拒绝（`:165-167`）同样处理。
- **头文件的范围声明同步更正**（C11：注释必须陈述当前代码事实）。`include/rtsc/proto/h264.h:11` 原写"4:2:0 / 4:4:4 chroma"，改为"4:2:0 chroma"；`H264Frame` 的平面注释（`:138-139` 附近）删去 4:4:4 分支说明。批585 曾把它登记为"未做"，批594 确立"不支持的语法必须拒绝"的原则后，本批把它从"静默错画"收成"显式拒绝"。
- **对照用例与主用例只差一个字段**。`Sps444_64x64()` 与 4:2:0 版本共用同一字段顺序，只在 `chroma_format_idc`（及 4:4:4 专属的 `separate_colour_plane_flag`）上不同，因此红证能确定拒绝理由就是色度格式，而不是高位深分支里的其他校验。
- 变异数据：删掉无条件的 4:4:4 拒绝（只留 `separate_colour_plane` 检查）→ `:1458` 一红。绿证 h264 **50 tests / 314 checks**。
- Release/Debug 0 error 0 warning；ctest 95/95×2；真机回环 438.6fps、1310708 non-black、surfcmd_reject=0。


**批596：公开 API 的参数域必须与内部表域一致**
- `CavlcDecodeCoeffs(H264BitReader&, size_t, int nC, ...)` 是公开 API，内部用 `nC_tab[nC]`（4 行）查上下文；`nC >= 4` 或负数会**在消费任何比特前**越界读。内部唯一调用点传常量 0，端到端测试永远碰不到。修复 `h264.cpp:836-841`（`nC < 0 || nC > 3` → InvalidField）。
- 判据：**每个收整型参数的公开函数，都要问"任意 int 会不会让内部索引/移位越界"**。与批590（QP 越界左移）、批592（SPS 宏块数回绕）同类：**输入域宽于内部表的定义域**。
- 红证要遍历边界值而非单点：`nC = 4 / 8 / -1` 三点才能同时锁住上下界（只测 4 时，删掉负向界的变异存活）。

**同批排除的候选（均附证据，勿重复投入）**
- `window_mappings_` 仅作诊断存储、无渲染消费者 → 加尺寸校验属投机功能。
- `MapViewportPoint` 已有 `vt.width/height <= 0` 守卫；`ReadSecBuf` 校验 `offset<=size` 且 `len<=size-offset`；`DecodeAvPairs` 逐项校验；`kAuthenticateHeaderSize=88 >= 72+16`（MIC 偏移安全）。
- `ParseRdpGfxWireToSurface1/2` 均有 `bitmap_data_length > size-at` 检查；`ClassifyBrushForm` 按 format 精确比对字节数（8 / 16+4bpp / 64bpp）。
- [MS-RDPEGFX] 2.2.2.11 未规定 START_FRAME 的 frameId 单调性 → `OnStartFrame` 覆盖旧 id 不构成违规。


**批597：4 位线缆字段被当 int 用**
- `RFX_COMPONENT_CODEC_QUANT` 的十个 BitPos 是**半字节**（[MS-RDPEGFX] 2.2.4.2.1.5.2；FreeRDP 用 `b & 0x0F` / `b >> 4` 读取），值域 0..15。但 `RfxDecodeProgressiveTileFirst` 与 `RfxProgressiveUpgradeComponent` 都收 `uint8_t*`，并直接把它当移位量（`rfx_progressive.cpp:603/605/607/759/764`）→ `1 << 200` 发生在写任何像素之前。
- **差值与移位量是两个独立的量**：upgrade 只校验 `num_bits = prev - curr <= 15`（`:690`），`prev=200 / curr=190` 差值合法而移位量越界。修复必须**同时**校验 prev 与 curr（只查 curr 的变异 B 由 `prev=200` 抓出）。
- 修复：新增内部 `BitPosInRange`（nullptr + 十项 `<= 15`），两个入口首行调用。
- 红证 16/31/200 与 16/190/200 共 6 点；对照 BitPos=15、15→12 仍 Ok。绿证 **28 tests / 112 checks**。


**批598：无符号宽类型收窄成有符号偏移前必须比对上界**
- `HostFileSystem::Read` 把 `DR_READ_REQ` 的 uint64 offset（`rdpdr.cpp:636`，无上界）`static_cast<std::streamoff>`。> INT64_MAX 变负数，`seekg` 置 failbit，`read()` 取 0 字节，`gcount()==0`，函数**返回 true + 空数据**；调用方（`rdpdr_client.cpp:765-773`）据此回 `kStatusSuccess`、`length=0`——**非法偏移被伪装成正常 EOF**。
- 修复：`file_system.cpp` 新增 `OffsetFitsStream`（`<= numeric_limits<std::streamoff>::max()`），`Read` 与 `Write` 都在 seek 前调用。`static_cast` 到 `streamoff` 是合法窄化、不抛不报，所以**EOF 与非法偏移只能靠返回值语义区分**，原实现把两者合并了。
- **判据：任何 wire 的 `uint64_t` 转有符号流/指针偏移，必须显式比对上界**；同型审查要找 `static_cast<std::streamoff>`、`static_cast<std::streamsize>`、`static_cast<long>`、`static_cast<int64_t>`。
- 变异要点：把上界写成 `INT64_MAX + 1` 才能证明测试锁的是精确边界，而不是"任何大数"。
- 测试：红证 `0x8000000000000000` / `0xFFFFFFFFFFFFFFFF` 两点；对照 `Read(id, 5, 0, tail)` 在 EOF 的零长读仍须成功（防守卫误拒合法 EOF）。绿证 rdpdr **159 tests / 1542 checks**。


**批599：公开结构体的合法值域必须由消费端强制**
- `RfxQuant::values` 是 `uint8_t[10]`（`rfx.h:128`）。解析端（`rfx_tile.cpp:56-65`、`rfx_progressive.cpp:360-369`）只用 `& 0x0F` / `>> 4` 保证解析出的值 <= 15，但结构体是公开的，**任何调用方都能写 200**。`DequantBlock` 原只挡 `quant <= 1`，quant=18 即 `int16 << 17`（提升为 int 后溢出）→ UB。
- 修复：`rfx_quant.cpp:24-31` 改为 `quant <= 1 || quant > 15`。**校验放在消费端，不是解析端**——"生产端恰好只产生小值"不是不变量。
- **上界必须取规范能表达的最大合法值（4 位 → 15），不能更紧**：`1 << 14 = 16384` 仍在 int16 内；收到 14 会让合法流被静默丢弃。所以变异必须双向：A 删上界（应红）、B 上界减一（也应红）。只做 A 无法证明"不太紧"。
- 红证 18/64/255 三点；对照 `quant=15` 断言 `1<<14==16384`。绿证 rfx_quant **10 tests / 20492 checks**。


**批600：`2*mag±sign` 映射的上界必须从映射函数反解，不能照抄相邻分支**
- `GetIntFrom2MagSign(mag)`（`rfx_rlgr.cpp:93-98`）对偶数返回 `+mag/2`、奇数返回 `-(mag+1)/2`。因此 `mag` 合法上限是 **65535**（→ -32768），而 RL 分支检查的是"幅值+1 <= 32767"——两个分支的量纲不同。
- **照抄相邻分支的阈值会误拒合法数据**：我第一版按 32767 设 GR 上界，`-32768` 立刻被拒，对照组红 2 条。定上界必须回到映射公式反解。
- GR 分支的 `vk` 是"连续 1 的个数"，**无位宽束缚**，`mag = (vk << kr) | suffix` 可达 32 位；`int16_t` 返回会静默截断成看似合法的系数。RL 分支有检查、GR 分支原来没有——**同型不对称检查是本仓的高频缺陷模式**（另见批594 slice_type/idr_pic_id、批591 QP 求和）。
- 红证构造必须逐位复刻解码器状态机：手算 kp 会漏掉 kr 的同步漂移（第一版 6 个 RL 符号后 kr 涨到 10，mag 只有 40，红证假通过）。正确做法是照抄解码路径算 kp/kr，或直接写镜像发射器。
- 绿证 rfx_rlgr **10 tests / 845 checks**；变异 A 删上界 1 红、B 上界 65534 2 红。


**批601：「红了」不等于「守卫生效」——状态值必须精确断言**
- `Status` 枚举（`include/rtsc/proto/byte_order.h:11-19`）：`Ok=0, NeedMoreData=1, InvalidVersion, InvalidReserved, InvalidLength, InvalidType, InvalidField=6`。`NeedMoreData` 与 `InvalidField` 都表现为"测试红"，但语义完全相反：前者是流不够长，后者才是校验拒绝。
- 断言必须写 `CHECK(st == Status::InvalidField)`，**禁止 `CHECK(st != Status::Ok)`**；同时用 `printf` 打出实际 `st` 与 `decoded.size()`。
- **检验红证真伪的可靠手段：把守卫删掉再跑一遍**。必须观察到越界值被接受的可观测输出（本批 `accepted RLGR3 pair, decoded 4 values`），才算红证成立。"修复后测试变绿"不能单独作为证据。
- 构造型红证必须先算清「解码器在这条路径上还要读多少位」。`sum=131070` → `GetMinBits(sum)=17`，必须补 17 位 `val1` 后缀；少补就退化成 `NeedMoreData`。尾部多补 0 无害，少补一定会失步。


**批602：同一函数的每个参数都要独立审计边界**
- `CavlcDecodeCoeffs(H264BitReader&, size_t num_coeffs, int nC, const uint8_t* scan, int16_t* out)` 有**两个**独立的"参数域宽于内部表域"缺陷：`nC` 索引 4 行表（批596 修）、`num_coeffs` 索引 16 项 `scan` 表（批602 修）。修完一个不能停止，必须把该函数**全部参数**逐个对照内部表/数组长度。
- 判据：函数体内凡出现 `x[param]` 或 `x[param 派生索引]`，就必须在入口校验该 param 不超过 `x` 的长度；`size_t` 参数尤其危险，因为调用方可以传任意大值而编译器不会警告。
- 边界变异选"恰好差一"（上界 16 → 15）能让主路径全部暴露（h264.cpp:476 就传 16，收紧后 20+ 条测试红），比"差很多"更有说服力。
- **死代码里的缺陷不要擅自修**：`IntraPred4x4` 的 mode 3/4 用 `B[i]`（i 最大 6）读只有 4 项的 `B[4]`（h264.cpp:802-803/:814-815），但该函数全仓零调用者。修改未接线代码属 C6 投机功能 / C7 改非必要处 —— 记录并上报，由用户裁决。
- 绿证 h264 **54 tests / 325 checks**。



**批603 附：文档与代码范围必须同步（C11）**
- 批595 已在 `h264.cpp:168-178` 无条件拒绝 4:4:4，但 `src/proto/h264.cpp:4` 与 `tests/test_h264.cpp:4` 的头部注释仍写 "4:2:0 / 4:4:4 chroma"，`h264.cpp:409-415` 还留着不可达的 `kYuv444` 分支。
- 已改注释为 "4:2:0 chroma (4:2:2 and 4:4:4 are rejected)"。**改行为时必须同批搜索并修正所有描述该行为的注释**，否则后续审计会被误导。
- `h264.cpp:168-179` 的 `separate_colour_plane` 读取后两个分支返回同一个值，属可合并死分支（未改：不影响行为，且读取该位是保持 SPS 语法解析正确的必要步骤）。


**批604：先写修复再补测试 = 必出假测试**
- 本批的 progressive upgrade 修复（copy-then-commit）先写实现、后补测试，测试**通过但仍是假测试**：构造的 TILE_UPGRADE 里 Cb 是空流，空流也返回 Ok，从未进入"Y 成功 / Cb 失败"的分支。这是批601 教训的复发，说明「红证先行」必须作为不可跳过的硬步骤。
- **判定"状态可分歧"前必须枚举所有失败返回路径，并检查它们是否依赖各分量各自的输入**。`RfxProgressiveUpgradeComponent` 的三个调用共用同一组 `prev_bit_pos`/`curr_bit_pos`，`BitPosInRange` 校验必然同进同退；SRL 流耗尽时 `SrlBitReader::GetBit` 返回 false 而非错误。→ 三分量成败不可分歧，该状态**不可达**，不是缺陷。
- **模型级局限不能伪装成单点 bug 修掉**：`left_luma` 写回漏 `by` 偏移是真的（`h264.cpp:522` 写 `[i/4]`、`:618` 读 `[by+i]`），但 `bx>0` 时左侧邻居在宏块内部，16 项缓冲无法表达，单独补 `by` 会让最左宏块自引用而更错。属 Phase 1 简化模型（`h264.cpp:527` 明示 simplified）的固有局限，只能记录。
- **注释里的 `file:line` 引用属于可验证事实**（C11）：`h264.cpp:172` 引用 `:520`/`:836` 在批603 修改后已偏移（现为 `}` 与注释），必须改为 `:529`/`:941` 并逐行复核。今后改码导致行号位移时，同批内必须重算所有引用。
- **回退必须验证到字节级**：回退后用 `-ceq` 比对基线与当前文件，并统计特征串（`y_next`/`atomic`）残留为 0，才可认定干净。


**批605：出站参数必须落在自己会接受的范围内**
- `SetFileTransferWindow`（`cliprdr_client.cpp:761`）是公开 API，无上界；同类在 `OnFileContentsRequest:911` 用 `kMaxServeRange`（1 MiB）拒绝入站 RANGE。窗口设 4 MiB 时本端发出 `cbRequested = 4194304`，**超过自己会拒绝的尺寸**——自相矛盾的请求，严格对端必以 FAIL 中止传输。
- 判据：**任何"出站上限"必须与同类对"入站上限"的校验值一致**。审查时成对检查 `set_*`/`Set*` 配置 API 与对应的需求校验点。
- **多层防护的单层变异必然存活，这不是假测试**。本批两层钳制（`SetFileTransferWindow` + `SendFileRangeRequest`），单删任一层测试仍绿，因为另一层维持了不变量；这是纵深防御的正确表现。有效变异必须**枚举层数后同时删除全部层**（MUTAB），此时才红并打印 `requested 4194304 / limit 1048576`。
- 相似误区：判定"短读是缺陷"前必须检查消费端是否校验长度。`DropFileList::read_range` 的短读被 `OnFileContentsResponse:1077` 的严格长度校验判失败（fail-close），不产生损坏文件，缺陷强度不足。


**批606：编码器必须镜像对端重组器的上限（第三例"出站不超出对端接受域"）**
- `BuildDynvcDataPdus`（`drdynvc.cpp:194`）把 `data.size()` 写进 DYNVC_DATA_FIRST 的 32 位 `Length`；对端 `DynvcReassembler::Feed:221` 明确 `if (pdu.length > kMaxMessageLength) return false`（16 MiB）。编码器无对应校验 → >16 MiB 消息被切成 11185 个 PDU 正常发出，接收方按规范整条丢弃，**两端都不报错**。
- 修复：`drdynvc.cpp:185-190` 入口 `if (data.size() > DynvcReassembler::kMaxMessageLength) return pdus;`。
- 三例同型（批597 BitPos / 批605 文件窗口 / 批606 DYNVC 消息）：**出站参数的上限必须与同一仓库里对端/自身的入站校验值一致**。审查法：找到一个 `> kMaxX` 的入站检查后，立刻搜该 `kMaxX` 在编码方向是否也被使用。
- 测试选层：缺陷在 proto 的 `BuildDynvcDataPdus`，直接在该层测，不为测一个上限而搭整套 channel 脚手架。
- 绿证 drdynvc **23 tests / 235 checks**；变异 A（上限×2）1 红、B（上限-1）1 红。


**批607：第四例"编码器必须镜像对端重组器上限"（把 size() 写进协议长度字段）**
- `FragmentChannelMessage`（`channel.cpp:95-98`）把 `message.size()` 写进 CHANNEL_PDU_HEADER 的 32 位 `Length`；接收侧 `ChannelReassembler::Feed:37`/`:57-58` 拒 `> kMaxChannelMessageBytes`（16 MiB）。编码器无校验 → 16777217 字节被切成 10486 片发出，接收方整条丢弃而发送侧报成功。
- 修复：`channel.cpp:88-93` 入口 `if (message.size() > kMaxChannelMessageBytes) return chunks;`。
- **通用审查法（现已四例：批597/605/606/607）**：搜 `> kMax*` 形式的入站检查，对每一个找到的 `kMax*`，立刻检查编码方向是否也用了同一常量。凡把 `size()` 写进协议长度字段的函数，都属高危点。
- Red flag：编码器返回"空 vector / false"作为拒绝时，**调用方可能仍报成功**（本批 `SendChannelData` 同批606 的问题）。拒绝必须可观测。
- 绿证 channel **17 tests / 114 checks**；变异 A（上限×2）1 红、B（上限-1）1 红。


**批608：协议字段位宽本身就是上限来源（第五例）**
- `BuildSndPdu`（`rdpsnd.cpp:57`）原写 `p.body_size = static_cast<uint16_t>(body.size())`，而 `SndPdu::parse:44-48` 无条件信任该字段切出 body。超 65535 时 `body_size` 回绕，接收方切短 body、剩余字节被当成下一条 PDU 头 → **静默失步**。
- 前四例（597/605/606/607）的上限是安全策略常量 `kMax*`；本例是**协议字段位宽 uint16**。审查法补充：**凡 `static_cast<uint8_t/uint16_t/uint32_t>(x.size())` 都必须先验证 `x.size()` 能放进该位宽**。
- 关键点：`kMaxWave2Data`(=65535-12) 只在 `rdpsnd_server.cpp:411` 的 `EmitWave2` 用，那条路径安全；缺陷在**公开 builder** 层，用「搜 `> kMax`」扫不到，必须按「搜 `static_cast<uintN_t>(...)size()`」扫。
- 绿证 rdpsnd **26 tests / 154 checks**；变异 A（上限×2）1 红、B（上限-1）4 红。



## 【压缩索引】批 500-765(2026-11-16 .. 11-22 缺陷档案)

> W8 裁剪:原 1047 行验证过程压成一行一条的缺陷索引;原始全文备份于 `.opencode/backups/trim20261125/memory-seg-610-765.txt`(含全部变异矩阵、红绿证据与偏差记录),核查时读该文件。
> 保留口径:每条只留"缺陷定位 + 首句";仍生效的 UNVERIFIED/未验证项见文末各批条目,不在此重复。

- 批624：TS_URB_SELECT_CONFIGURATION_RESULT.encode 不校验总量 + 静默丢弃失败的子接口（批617 遗留收口） || 缺陷**：rdpusb.cpp:920-929 RdpUsbTsUrbSelectConfigurationResult::encode 先写 interfaces.size(…
- 批625：请求侧 SELECT_CONFIGURATION / SELECT_INTERFACE 的 encode 静默丢失败子接口（C9 同型遗留） || 缺陷**：rdpusb.cpp:337-350 RdpUsbTsUrbSelectConfiguration::encode 在 i.encode() 返回空（子接口 u16 …
- 批626：HTTP 响应状态码用 std::atoi 解析（非法码静默变 0 或前缀数字） || 缺陷**：gateway.cpp:294 message.status_code = std::atoi(status.target.c_str())；HttpRequestL…
- 批627：IO_CONTROL 的 OutputBufferSize（对端 u32）无上限，STATUS_BUFFER_TOO_SMALL 分支直接按它分配 || 缺陷**：rdpusb_client.cpp:425 `output.assign(req.output_buffer_size, 0)`；req.output_buffer_…
- 批628：X.224 CRQ 的 Length Indicator（uint8_t）无上限，cookie 超长时静默回绕 || 缺陷**：connection_initiation.cpp:37/43 `tpdu.length_indicator = static_cast<uint8_t>(6 + b…
- 批629：WriteCapabilitySets / ConfirmActivePdu::encode 的三处 u16 长度无界 || 缺陷**：capabilities.cpp:169-181 WriteCapabilitySets 直接写 out_count=uint16(sets.size())、out_…
- 批630：RdpdrDeviceAnnounce::encode 写 device_data_length 字段却发 device_data.size() 字节（长度与数据不同源） || 缺陷**：rdpdr.cpp:418-426 encode 用 w.u32le(device_data_length) 写长度、用 device_data.size() 写数据…
- 批631：rtsc_server_host 的 --port / --monitor 用 std::atoi，非法值静默变成 0 || 缺陷**：tools/rtsc_server/main.cpp:234 `opt.port = static_cast<uint16_t>(std::atoi(v.c_str(…
- 批632：rtsc_gui 的 --ui-debug-port 与位置端口用 std::atoi，非法值静默变 0 || 缺陷**：tools/rtsc_gui/main.cpp:870/874 `ui_debug_port = static_cast<uint16_t>(std::atoi(..…
- 批633：rtsc_gui 位置参数 width/height/fit/viewport 用 std::atoi，非法值静默变 0 || 缺陷**：tools/rtsc_gui/main.cpp 位置参数解析：width(:1294-1300)、height(:1299-1306)、fit(:1320-1322)…
- 批634：rtsc_connect 位置端口 + rtsc_gui multimon 的 std::atoi 静默变 0（atoi 清零收口） || 缺陷**：tools/rtsc_connect/main.cpp:81 `args.size() >= 2 ? static_cast<uint16_t>(std::atoi(…
- 批635：rtsc_gui --bpp 的 atoi 前缀截断绕过白名单（换向后命中） || 背景**：前 20+ 轮扫描 smartcard/file_system/rail/rdpsnd/cliprdr/rdpdr/credssp/gateway_transport…
- 批636：rtsc_gui zoom 位置参数的 std::atof 静默退化 || 缺陷**：tools/rtsc_gui/main.cpp:1412-1413 `has_zoom = std::atof(args[8]) > 0.0`。atof 在首个非数字…
- 批637：encoder 返回空时发送方静默成功（两处） || 缺陷①**：src/channel/drdynvc_client.cpp:443 `for (const auto& pdu : BuildDynvcDataPdus(...)…
- 批638：RdpdrReadRsp::encode 的 Length 与 Data 不同源（批630 同型点） || 缺陷**：src/proto/rdpdr.cpp:655-656 先 `w.u32le(length)`（调用方字段）再 `w.bytes(data.data(), data.…
- 批639：RdpdrClientNameRequest::encode 的 ComputerNameLen 与 ComputerName 不同源（批630/638 同型第三处） || 缺陷**：src/proto/rdpdr.cpp:221-222 先 `w.u32le(computer_name_len)`（调用方字段）再 `w.bytes(compute…
- 批640：RdpUsbTransferOutRequest::encode 的 output_buffer_size 与 output_buffer 不同源 || 缺陷**：src/proto/rdpusb.cpp:699-700 先 `w.u32le(output_buffer_size)`（调用方字段）再 `w.bytes(outpu…
- 批641：换向 — src/client 与 src/debug 未审路径审查 + 工作区备份清理（无代码改动） || 换向依据**：批639/640「长度字段紧跟数据」模式已全仓扫尽（8 处全核对）；本轮转审 src/client（resample/view/session_info/grap…
- 批642：UsbDeviceWin32::CancelRequest 只中止 OUT 管道，漏掉全部 IN 管道 || 缺陷**：src/usb/usb_win32.cpp:302-309 `CancelRequest` 硬编码 `for (UCHAR pipe = 0x01; pipe <= …
- 批643：PendingCommandQueue::Run 超时后 in_flight_ 悬垂（写入已销毁栈帧） || 缺陷**：src/debug/pending_command_queue.cpp Run 超时分支只从 queue_ 里摘除命令；但 Pop() 已把命令从队列取出时（渲染循环…
- 批644：设备通道关闭时 RdpUsbClient 未通知 provider（设备残留于应用视图） || 缺陷**：src/channel/rdpusb_client.cpp OnChannelClosed 对设备通道只做 `devices_.erase` + `channel_t…
- 批645：CliprdrServer::OnFormatList 畸形列表先清空成员（部分提交，丢失上一份有效列表） || 缺陷**：src/channel/cliprdr_server.cpp OnFormatList 在解析前就 `remote_formats_.clear()`（原 :230）…
- 批646：RdpdrClient 重连复位漏清 file_paths_/pending_delete_/pending_rename_（跨会话误删文件） || 缺陷**：src/channel/rdpdr_client.cpp OnServerAnnounce 的重连分支（[MS-RDPEFS] 3.3.5.1.2，server_an…
- 批647：DrdynvcClient::CloseChannel 对 pending 通道只发 CLOSE 不撤销请求（迟到 CREATE_RSP 复活已关闭通道） || 缺陷**：src/channel/drdynvc_client.cpp CloseChannel 的本地关闭簿记只有 `if (open_channels_.erase(cha…
- 批648：批647 修复引入回归——清空 pending_ 使迟到 CREATE_RSP 被误判为 CREATE_REQ（回送多余拒绝 PDU） || 缺陷（由批647 的修复引入，本轮自查发现）**：src/channel/drdynvc_client.cpp 的 ConsumeBundlePdu 靠 `pending_id…
- 批649：Reset() 漏清计数器——RdpGfxClient::advertise_count_ 与 DrdynvcClient::refused_close_count_（跨会话计数混合） || 缺陷**：D8 要求「重启必须复位全部标志、计数、标记」。两个通道客户端的 Reset() 都清了同批计数却各漏一个：
- 批650：RdpGfxClient::OnChannelClosed 漏清 last_frame_id_/total_frames_decoded_（帧计数跨会话累加） || 缺陷**：src/channel/rdpgfx_client.cpp OnChannelClosed（:425-435）只清 `current_frame_id_`/`fram…
- 批651：RdpdrClient::OnServerAnnounce 重连未失效智能卡在途调用（跨会话完成泄漏） || 缺陷**：src/channel/rdpdr_client.cpp OnServerAnnounce 的 resets_sequence 分支（:459-491）按 [MS-R…
- 批652：RdpGfxClient::DispatchWire 只分发一个 PDU，同一缓冲区的后续 PDU 被静默丢弃 || 缺陷**：[MS-RDPEGFX] 2.1 明确「Decoding one RDP_SEGMENTED_DATA structure yields one or more gr…
- 批653：GraphicsPipeline::ApplyRemoteFxStream 未校验 tile 的 quantIdx 是否落在 numQuant 内（用伪造量化表绘出错误像素） || 缺陷**：src/client/graphics.cpp ApplyRemoteFxStream（:2068-2127）只校验 `quant_data.size() >= nu…
- 批654：GraphicsPipeline 的保留式 progressive tile 网格在 surface 被替换后未清零（跨会话/跨尺寸用旧系数绘制） || 缺陷**：`progressive_tiles_` 保存每个 tile 网格位置的 DecDwtQ 系数（[MS-RDPEGFX] 3.3.8.2），索引口径是 `y_idx …
- 批655：OrderEngine 无 Reset —— 重连继承上一会话的 orderType 与 brush 缓存 || 缺陷**：`GraphicsPipeline` 持有一个跨会话复用的 `render::OrderEngine`（graphics.h:610），但该类**根本没有 Reset…
- 批656：服务端诊断快照遗漏 RdpdrServer::user_loggedon_count（DR_CORE_USER_LOGGEDON 不可观测） || 缺陷**：`RdpdrServer` 在 DR_CORE_CLIENTID_CONFIRM 之后发送 DR_CORE_USER_LOGGEDON 并 `++user_logge…
- 批657：IntraPred4x4 的 Down-Left / Down-Right 模式越界读 B[4]（预测结果依赖栈内容） || 缺陷**：`IntraPred4x4`（src/proto/h264.cpp:770-828）声明 `int16_t A[4], B[4]`（:774），但 [H.264] 8…
- 批658：关闭批654 遗留的 Resize 路径"无独立可归因变异体"缺口（本批未发现新产品缺陷） || 背景**：批654 修复 progressive_tiles_ 跨 surface 失效时，`Resize()` 路径的两条语句（`progressive_tiles_.cle…
- 批659：扫描 src/server（5120 行，首次系统排查）——未发现新缺陷，且主动写的补充用例被证伪后删除 || 排查对象与结论（四方向全部排空）**：
- 批660：desktop_gdi ResolveCaptureRect 负偏移裁剪只移动原点、不收缩尺寸（捕获区越界外扩） || 缺陷**：`ResolveCaptureRect`（src/server/desktop_gdi.cpp:145-169）在 x/y 为负把 rect 推出虚拟屏左/上边界时，…
- 批662：server.cpp Stop() 内 5 行注释逐字重复（C11 违反）；同批协议流程排查无新缺陷 || 缺陷**：`RdpServer::Stop()`（src/server/server.cpp:2919-2928）有一段 5 行的注释被逐字复制了两遍（"Ask every l…
- 批664：RdpGfxClient 不解包 RDP_SEGMENTED_DATA（0xE0）——真实服务器上 RDPGFX 完全不可用 || 缺陷**：`RdpGfxClient::OnChannelData` 把每个重组后的 DVC 消息**直接**当作 `RDPGFX_HEADER` 数组处理（原 :216-23…
- 批665：CACHE_IMPORT_REPLY 无消费者 —— 服务器回复被静默丢弃 || 缺陷**：`RdpGfxClient::DispatchWire` 已分发 `kCacheImportReply`（0x0011），但 `tools/rtsc_gui/main…
- 批666：END_FRAME 无 START_FRAME 时被丢弃 —— 违反 [MS-RDPEGFX] 3.3.5.12 的 MUST ack || 规范依据**（[webfetch] learn.microsoft.com 三页，2025-08-11 版）：
- 批666（续）：按用户裁决 A 修改冲突测试 || 裁决**：用户选 A —— 承认 `rdpgfx_client_end_frame_without_start_is_ignored` 的断言与 [MS-RDPEGFX] 3.…
- 批667：START_FRAME 回调未在 main.cpp 接线 || 缺陷**：`set_start_frame_callback`（include/rtsc/channel/rdpgfx_client.h:118）已定义、`DispatchWi…
- 批667（续）：补帧内匹配的可变异测试 || 缺口**：批667 接线后仅有一条纯接线改动（无断言可证伪，违反第16条变异要求）。补一条覆盖批666 修复核心分支的测试。
- 批668：渐进解码的位放大用 static_cast 截断而非饱和 —— 合法码流静默损坏 || 规范依据**（[webfetch] MS-RDPEGFX "Extra Quantization"）：BitPos(0%) = 15 合法，0 <= BitPos < 15（c…
- 批669：totalLength == 0x8000（T.128 FlowPDU）未按规范忽略 || 规范依据**（[webfetch] MS-RDPBCGR 2.2.8.1.1.1.1 Share Control Header）：`totalLength`: "The tot…
- 批670：FlowPDU 忽略扩展到 Client 图形路径（批669 遗留面） || 批669 遗留**：`is_flow_pdu()` 只接入了 `SessionSetupMachine::OnPdu`；其余 total_length 校验点未逐点接入。
- 批671：三模块解析/绘制路径审查（无新缺陷，附证据） || 范围**：`src/proto/licensing.cpp`(664) + `src/proto/smartcard.cpp`(1619,解析段) + `src/render/…
- 批672：config/util/clipboard/audio 四模块审查（无新缺陷，附证据） || 范围**：`src/config/rdp_file.cpp`(369) + `src/config/credential_store_win32.cpp`(112) + `sr…
- 批673：credssp / security 模块审查（无新缺陷，附证据） || 范围**：`src/credssp/ts_request.cpp`(504) + `src/credssp/ntlm.cpp`(449) + `src/security/con…
- 批674：credssp.cpp / credssp_server.cpp / standard_rdp_security.cpp / server_security_layer.cpp 审查（无新缺陷） || credssp.cpp（客户端状态机）**：`OnServerResponse`(:115) step kFailed/kDone/kNotStarted 各自拒绝；error…
- 批675：rdpdr / usb / smartcard backend 审查（无新缺陷，附证据） || 范围**：`src/rdpdr/file_system.cpp`(624) + `drive_enum_win32.cpp`(172) + `lock_table.cpp`(7…
- 批676：crypto / debug / ui 模块审查（无新缺陷，附证据） || 范围**：`src/crypto/hash.cpp`(413) + `rdp_security.cpp`(190) + `rsa_server.cpp`(232) + `rsa…
- 批677：ui/window_win32 + graphics 指针解码段审查（无新缺陷，附证据） || 范围**：`src/ui/window_win32.cpp`(1193) + `src/client/graphics.cpp` 指针解码段(:2328-2721)。
- 批678：tpkt / x224 / display_control / multimon 解析器审查（无新缺陷） || tpkt.cpp**：`parse`(:5) `size<kSize` 拒、version/reserved 校验；`validate`(:14) `length<kSize …
- 批679：cliprdr / rail 解析器审查（无新缺陷） || cliprdr.cpp**：`CliprdrPdu::parse`(:45) `size < kSize + data_len` 拒后再 assign；`CliprdrForm…
- 批680：rdpdr.cpp 全文审查（无新缺陷） || 通用**：`ReadCoreHeader`(:13) component+packetId 双白名单；`ValidateUtf16PathLength`(:25) 长度须 ≥2…
- 批681：mcs.cpp / mcs_domain.cpp 审查（无新缺陷） || mcs.cpp**：`read_mcs_application_tag`(:99) 手工吃多字节 BER tag（0x7F 0x65/0x66），长度解析 `n==0 || n…
- 批682：capabilities.cpp 能力集解析审查（无新缺陷，含死函数登记） || 核心机制**：`ParseCapabilitySets`(:124) 先查 `combined_length >= 4`（防减法下溢）、`size >= window`；逐 s…
- 批683：全量回归验证（无代码改动） || 动机**：连续八批（675-682）零缺陷，按 G4b「连续两轮无新信息必须换向」，换向目标选「既有修复的回归稳定性验证」——这比对已审遍的解析器做重复扫描更有价值。
- 批684：graphics.cpp RenderTo / DrawCursor / SavePersistentBitmapCache 审查（无缺陷） || FirstDestShowingSource**(:2185) 注释给出完整推导：`src(d)=((2d+1)S-1)/(2D)`，解 `src(d)>=v` 得 `d = …
- 批685-692:服务端 RDPGFX 输出与 DVC 分片语义 || 服务端必须先做 DVC server manager**:[MS-RDPEDYC] 2.2.1 规定 DYNVC_CAPS_REQ 由服务端发起,客户端只回 CAPS_RSP。…
- 批693:RDPGFX surface 生命周期(新代码审计换向) || 规范**:[MS-RDPEGFX] 3.2.5.1 要求 WIRE_TO_SURFACE 的 target surface「MUST exist on the client」;…
- 批694:静态通道上限可观测性 + RDPGFX surface 生命周期 + FRAME_ACK 流控 || 同型缺陷复发的教训**:批505 给 DynvcReassembler 加了 `overflowed` 出参,批506 断言「ChannelReassembler 无同型缺陷」…
- 批695:CACHE_IMPORT_OFFER 必须回复(规范三处独立信源交叉确认) || 缺陷**:服务端对客户端的 CACHE_IMPORT_OFFER 只计数不回复,违反 [MS-RDPEGFX] 1.5.2「server must be capable of …
- 批696:SendFrame 的失败路径必须闭合帧(帧状态机配对) || 缺陷**:`RdpGfxServer::SendFrame` 在 START_FRAME(:227)已发送后,WIRE_TO_SURFACE 失败(:245)直接 `retur…
- 批697:复位函数字段对齐(同型第 4 次,脚本化审计生效) || 缺陷**:`RdpGfxClient::OnChannelClosed` 只清 ready_/caps_/帧状态/cache_import_reply_count_,而 `Re…
- 批698:RdpUsbClient 关闭路径复位对齐(同型第 5 次) || 缺陷**:`RdpUsbClient::OnChannelClosed(控制通道)` 只清 control_channel_/state_/version_/last_devi…
- 批699:RESET_GRAPHICS 必须清 Unacknowledged Frames(同连接内协议重置) || 缺陷**:`RdpGfxServer::SendResetGraphics` 只清 `surface_ready_`,未清 `frames_in_flight_`/`clien…
- 批700:RDPGFX 入站消费分支完备性(零缺陷批次,无代码改动) || 换向理由**:批699 收尾后按 G4b「连续两轮无新信息必须换向」,从「服务端复位语义」转到「入站通道消息的分帧/批处理契约」。
- 批701:CAPS_CONFIRM 分支丢弃同批后续 PDU(同文件双契约不一致) || 缺陷**:`RdpGfxClient::OnDvcMessage` 在 `!ready_` 时把**整条缓冲区**交给 `ParseRdpGfxCapsConfirm` 并立即…
- 批702:DrdynvcClient 全族契约审计(零缺陷批次,无代码改动) || 换向理由**:批701 暴露「同一逻辑单元两套契约」模式,按第5条二推广到 `DrdynvcClient` 入站分发族与 RDPGFX 回调门控。
- 批703:Reset 语义下「未武装期忽略非 confirm」验证(零缺陷批次,无代码改动) || 换向理由**:批701 修复后,`!ready_` 分支从「解析整条缓冲区并 return」变成「切片后判 cmd_id」。必须回查这一改动是否仍满足 [MS-RDPEGFX]…
- 批704:OnDvcMessage 新循环的边界完备性(零缺陷批次,无代码改动) || 换向理由**:批701 把 `OnDvcMessage` 改成 while 循环并新增 `!ready_` 非 confirm 分支,按第5条二必须核查新控制流的边界(步长下界…
- 批705:客户端从不应用服务端 Monitor Layout PDU(真实缺陷,规范 2.2.12.1/3.2.5.12.1) || 缺陷**:`Client::OnSessionPdu` 慢路径只处理 `pdu_type2 == kUpdate`,Monitor Layout PDU 落入「known no…
- 批706:Monitor Layout 分支缺 totalLength 一致性校验(批705 新代码的缺陷) || 缺陷**:批705 在 `Client::OnSessionPdu` 新增的 `kMonitorLayout` 分支直接解析 body 并应用,未校验 `data_hdr.co…
- 批707:Monitor Layout 分支未处置 compressedType(3.2.5.2 MUST) || 缺陷**:`Client::OnSessionPdu` 的 `kMonitorLayout` 分支只校验 `total_length`,未检查 `compressed_type…
- 批708:SlowPathGraphicsUpdate::parse 缺压缩位判据(图形主路径同型缺口) || 缺陷**:批707 只在 `Client::OnSessionPdu` 的 Monitor Layout 分支补了 compressedType 判据,但同一 share da…
- 批709:ResetForReconnect 漏清图形管线 monitor layout(会话态复位差集) || 缺陷**:`Client::ResetForReconnect`(client.cpp:330)复位了 6 项会话态(reassembler/rejected-dump/poi…
- 批710:ResetForReconnect 漏清 RDPGFX 会话态 ADM(复位差集第二批) || 缺陷**:批709 补齐 monitor layout 后,机械枚举 graphics_ 全部会话态字段的「写入点 × 复位点」仍有一处缺口:`clearcodec_seq_`…
- 批711:ClearCodec storage 未随会话初始态复位(两处同型) || 缺陷**:`vbar_storage_`/`short_vbar_storage_`/`glyph_storage_` 的 `used` 标记是 channel-session…
- 批712:SessionSetupMachine S1 阶段丢弃 Monitor Layout(状态迁移表漏实现) || 缺陷**:`OnPdu` 的 `kWaitDemandActive`(S1)分支把除 licensing 外的**全部** share PDU 交给 `HandleDemand…
- 批713:Set Error Info 未校验 pduSource(规范 MUST 0 被当作通道 id 接受) || 缺陷**:`HandleSharePdu` 的 `case kSetErrorInfo` 只检查 body 长度,不校验 Share Control Header 的 `pdu…
- 批714:S1 阶段把非 Demand Active 的 share PDU 判为 malformed 并断链 || 缺陷**:`OnPdu` 的 S1(`kWaitDemandActive`)分支在 licensing/Monitor Layout 过滤后,把**其余一切** share P…
- 批715:Deactivation-Reactivation 未排除 Persistent Key List PDU || 缺陷**:`HandleDemandActive` 无条件按 `config_.persistent_key_list_enabled` 发送 Persistent Key L…
- 批716:重激活 Demand Active 未重建 Monitor Layout store || 缺陷**:`HandleDemandActive` 重建了 server_capabilities/share_id/server_channel_id/desktop,但**…
- 批717:记录类 share PDU 补 compressedType 压缩位判据 || 缺陷**:SessionSetupMachine::HandleSharePdu 与 S1 的 Monitor Layout 分支直接解析 Monitor Layout / S…
- 批718:服务端慢路径补 compressedType 压缩位判据 || 缺陷**:RdpSession::HandleSlowPathPdu(src/server/server.cpp)解析 ShareDataHeader 后直接按 pdu_typ…
- 批719:compressedType 消费点全库差集 + 恢复型编辑必须整文件回滚 || 清点**:全库 compressed_type/kPacketCompressed 消费点共 8 处(client.cpp:218 / output.cpp:277 / ses…
- 批720:重激活 DA 未携带 Bitmap 集时沿用上一会话桌面尺寸(会话态复位差集) || 缺陷**:SessionSetupMachine::HandleDemandActive(src/proto/session_setup.cpp)在解析 Demand Acti…
- 批721:ForEachCommand 接受未闭合 commands 数组的截断命令(分支完备) || 缺陷**:ui_debug_server.cpp ForEachCommand 在命令对象自身 depth 归零时即 fn()+break,随后 `if (depth != 0…
- 批722:重复且不一致 Content-Length 未被拒(对齐 gateway 口径) || 缺陷**:ui_debug_server.cpp ParseRequest 对 content-length 头逐个覆盖,已见长度时不做一致性校验——两个冲突的 Content…
- 批723:ui_debug_server 分支覆盖补齐 + 判定两处候选为死分支(纯测试批,生产码零改动) || 审计结论**:候选 B(ui_debug_server.cpp:370 `::send` 返回值丢弃)与 `:256 result.empty() -> ok:true` 均非…
- 批724:重激活 DA 未携带 Input 集时 server_input_flags 沿用上一会话(批720 同型差集) || 缺陷**:SessionSetupMachine::HandleDemandActive 对 desktop/monitor/bpp 做了清态(批716/720),但 `sta…
- 批725:重激活 DA 后 Set Error Info / Save Session Info 记录沿用上一会话(批716/720/724 同型收尾) || 缺陷**:HandleDemandActive 的清态覆盖了 capability 派生态(monitor/desktop/bpp/input_flags),但 `has_er…
- 批726:GraphicsPipeline::Resize 不清 monitor layout(重激活后旧监视器表面残留)+ HandleDemandActive 清态清单终检 || 缺陷**:Client::Pump 用 `graphics_.Resize(w,h)` 采纳重激活 Demand Active 的桌面尺寸(client.cpp:396),但 …
- 批727:RESET_GRAPHICS 重置范围与权威实现分歧(登记待议)+ 注释补规范对照 || 审计结论(不改生产行为)**:[webfetch [MS-RDPEGFX] Processing an RDPGFX_RESET_GRAPHICS_PDU f39e0c2d] …
- 批728:FRAME_ACKNOWLEDGE 必须是 per-id 移除(规范 MUST)+ MSBuild 陈旧 obj 陷阱复发 || 缺陷**:rdpgfx_server.cpp 原实现 `if (frames_in_flight_ > 0) --frames_in_flight_;` —— 计数近似替代 U…
- 批729:RDP_SEGMENTED_DATA 解包失败语义独立(诊断混装修正)+ MSBuild 陈旧 obj 二次复发 || 缺陷**:rdpgfx_client.cpp OnChannelData 的分段解包失败分支把失败计入 confirm_parse_fail_count_,而该计数(h: 注释…
- 批730:CAPS reset 必须丢弃分段历史(D8 状态复位差集)+ 变异注入破坏括号的教训 || 缺陷**:RdpGfxClient::ResendCapsAdvertise([MS-RDPEGFX] 3.3.5.19 MUST reset channel state)未重…
- 批731:补齐 MULTIPART(0xE1)客户端路径覆盖 + 构造样本的字段长度陷阱 || 背景**:批730 遗留『MULTIPART(0xE1) 在 client 侧零覆盖』。[READ:src/channel/rdpgfx_client.cpp:220-222]…
- 批732:MULTIPART 内压缩段经客户端路径的覆盖(批731 遗留)+ OnDvcMessage 循环终止性审计 || 背景**:批731 只覆盖了 MULTIPART 的 unencoded 单段。[READ:src/proto/bulk.cpp:209-226] 显示 DecompressM…
- 批733:分段 PDU 跨 DYNVC 分片的端到端覆盖(批732 遗留)+ reassembly 交付语义变异 || 背景**:批732 遗留『SINGLE 载荷被 DYNVC 显式分片』。此前所有 rdpgfx_client 分段用例都经 FeedDvc 单块整消息,DYNVC DATA_F…
- 批734:cliprdr 客户端 Lock/Unlock 畸形 body 静默丢弃(C7 同型不一致)+ 备份缺失偏差 || 缺陷**:CliprdrClient::OnLockClipData 对 `body.size()!=4` 静默 return;而 CliprdrServer::OnLockC…
- 批735:kMonitorReady 带 body 静默(注释自称 malformed => C11)+ 计数口径统一 || 缺陷**:CliprdrClient::OnPdu 的 kMonitorReady 分支注释写「a body makes the PDU malformed」,但实现为 `if…
- 批736:cliprdr server stale×eager 交错(C11 注释误导)+ 结构性互斥的回归固化 || 审计过程**:server 端 OnFormatList 先置 `pending_format_stale_`(:296-300),随后 :303-304 尝试 eager s…
- 批737:cliprdr client 未知 msgType 语义固化(SHOULD ignore)+ default 注释补全 || 审计结论(未发现新缺陷)**:(1)OnFileContentsResponse 的 SIZE/RANGE 状态机边界逐条核验——零文件(size=0)经 SendFileRa…
- 批738:cliprdr client 四处畸形 PDU 静默(C7 同型剩余实现点,统一计 malformed) || 审计过程**:逐条对比两端 OnPdu 各分支的 malformed 口径,建表发现 4 处 C7:同一 PDU 的畸形在 server 端计 malformed_pdu_co…
- 批739:cliprdr Reset 后 malformed 计数清零的回归(D8)+ 重连路径确认 || 背景**:批738 让 client 四处畸形 PDU 计入 malformed_pdu_count_,但没有任何用例证明该计数在 Reset() 后清零;而 GUI 重连路径…
- 批740:rdpgfx server OnDvcClosed 只清 6 项,per-session 计数跨关闭残留(C7/D8 同型) || 审计过程**:先查 client 侧 `segmented_decode_fail_count_` 等 Reset/close 清零已有专测(test_rdpgfx_clien…
- 批741:display_control client OnChannelClosed 与 Reset 清态不对称(C7 双缺陷) || 审计过程**:按批740 待办2 枚举各通道关闭/复位入口,得到 cliprdr_client.Reset、display_control_client.Reset+OnCha…
- 批742:server 诊断把 DRDYNVC 层与 RDPGFX 层畸形合并(混装,批729 同型)+ 拆分为两个字段 || 审计过程**:先按批741 待办2/3 核 rdpusb_client(Reset vs OnChannelClosed 控制通道 21 个字段全对称,无缺陷)与 drdynv…
- 批743:rdpgfx client 已订阅却解不开的 PDU 零观测(19 处静默)+ 新增 pdu_parse_fail_count_ || 审计过程**:批742 拆分 server 侧诊断后回看 client。[READ:src/channel/rdpgfx_client.cpp:295-503] Dispatc…
- 批744:两端 Format Data Request 无超时释放(第17条一「等待必须可解除」)+ 补齐超时机制 || 审计过程**:批736 曾把「两端 pending_format_ 无超时」记为待议(v1 简化)。本轮从第17条一出发重审:[READ:src/channel/cliprdr…
- 批745-753 合并:协议拒绝「计数→Reset→消费者」三件套的九轮收敛(C7/D8 同型家族) || 统一模式**:凡通道新增 per-session 拒绝计数,必须同批完成①计数注入(拒绝路径)②Reset/OnChannelClosed 双清③GUI 或 session_d…
- 批754:服务端 cliprdr 请求/应答计数接入诊断(补齐 7 项零车道) || 发现**:审计服务端通道访问器消费链,发现 `CliprdrServer` 有 7 个计数访问器从未进 `CliprdrCounters`/`FormatSessionDiag…
- 批755:GUI 客户端 file-clip 计数接入拒绝行(补齐 5 项零车道) || 发现**:批754 补了服务端 cliprdr,本轮对称审计 GUI 客户端:`CliprdrClient` 的 `file_contents_request_sent/req…
- 批756:GUI rdpdr 打开文件句柄数接入(C7 同型:open_printer/open_serial 有、open_file 无) || 发现**:GUI client 通道计数消费链普查(rail/rdpsnd/display_control/drdynvc/cliprdr/rdpdr)发现唯一缺口:`Rdpd…
- 批757:DrdynvcServer::client_channel_count 接入诊断(服务端消费链收尾) || 发现**:服务端通道计数消费链普查发现唯一真零消费:`DrdynvcServer::client_channel_count()`(对端开通的 DVC 通道数)仅 test_d…
- 批758:GUI rdpusb 当前挂载设备数接入(usb/smartcard backend 消费链普查) || 发现**:usb client 12 项访问器普查,唯一零 GUI 消费:`RdpUsbClient::device_count()`(当前在挂设备数);同结构体已有累计型 a…
- 批759:GUI graphics output mapping 接入(「当前态/几何」类缺口) || 发现**:GUI client「当前集」扫查(size_t 访问器+语义筛选)发现:`GraphicsPipeline::output_surface_id/origin_x/…
- 批760:GUI rail 扩展 ApplicationId 窗口接入(当前态/标识类缺口) || 发现**:rail client 全部访问器普查(含非计数当前态)发现 `has_app_id_ex()`/`app_id_ex_window()`([MS-RDPERP] 2…
- 批761:GUI dvc 协商协议版本接入(协议分支观测点) || 发现**:drdynvc_client 15 项访问器普查,唯一零 GUI 消费:`negotiated_version()`。该值是协议分支开关——客户端在 >=2 时写 p…
- 批762:GUI RDGSP 网关行补齐 upgraded/hresult 并纳入单测 || 发现**:gateway_transport 访问器普查(audit 范围:UdpTransport 的 UDP 计数因 GUI 从不创建 UdpTransport 而不属其观…
- 批763:FormatGatewayLine 由 POD 升级为真 RdgspTransport 联动 || 发现**:批762 的 gateway 用例仅以 POD 构造,只能证明格式化器自洽,**无法证明它与真实 RdgspTransport 的 upgraded()/hresul…
- 批764:入站 PDU 车道桥接由 POD 升级为真 Client 联动 || 发现**:批763 判据推广——main.cpp 中 FormatPduLine/FormatDataPlaneLine/FormatInputGateLine/FormatG…
- 批765:GraphicsUpdate 桥由 POD 升级为真 GraphicsPipeline 联动 || 发现**:批764 判据续用——main.cpp:3749 的 FormatGraphicsUpdateLine 由 `client.graphics()` 9 个访问器传参,…

## 渲染几何(2026-11-22 裁定)
- **fit 语义=非等比铺满**:mstsc ZoomLevel=100 走 StretchBlt,目标矩形=窗口客户区、两轴独立(scaling-evidence.md E1)。仓内 ComputeViewTransform fit 分支必须 sx=dst_w/src_w、sy=dst_h/src_h、x=y=0,禁止用 min(sx,sy) 等比(那样必然 letterbox 黑边)。
- t.scale 标量在 fit 下保留 min 语义仅供状态行;真实几何只读 scale_x/scale_y。
- 
esample.cpp 的 xmap/ymap 天然分轴独立(:289-296),非等比拉伸无需改采样器;ChooseResample 只按尺寸判定 kExact/kArea/kNearest 仍成立。
- **教训**:勘察 UI 现状前必须先全仓搜 ShowConnectionDialog/connect_dialog*,本仓已有经典 Win32 连接对话框(connect_dialog_win32.cpp,588 行),不要凭"无连接前界面"下结论。
- **教训**:Surface 是 RGBA8888(byte0=R);将来接 D2D 必须用 DXGI_FORMAT_R8G8B8A8_UNORM,用 B8G8R8A8 会红蓝互换。
## GUI 性能与视觉(2026-11-22)
- **present 热路径**:RgbaToBgra 是 present 的 78% 成本;SSSE3 pshufb(4px/16B)+ CPUID 运行时分派 + 64 位掩码移位兜底,1280x1024 全帧 0.35→0.14ms,present mean 0.546→0.331ms。禁用分派即 ratio 0.42>0.30 红(变异锚点:CpuHasSsse3 的 
eturn (info[2] & (1 << 9)) != 0)。
- **禁止**用 BI_BITFIELDS DIB 做零拷贝:GDI 走 DIB 引擎软转换,实测 masked→plain 17.47ms(plain 0.16ms)。
- **禁止**在 PresentRect 内直连 GetDC+BitBlt 替代 WM_PAINT:实测仅省 0.07ms,却要重解连接栏/菜单 GDI 叠加与双写正确性。
- **连接对话框**:已存在 connect_dialog_win32.cpp,批768 改造为深色 0x1E1F24 + 主按钮 0x2F6FED + 双页签(免密远控/密码校验);DWM 全套返回值必须全部忽略以静默降级(旧 Windows 无该属性)。MARGINS 必须用 1px 而非 -1(-1 让客户区变玻璃、自绘底色不可见)。CLI 参数齐全必须跳过对话框(main.cpp 两处调用点在 !have_endpoint / missing_credentials 分支内)。
- 并行子代理会撞同一文件(CMakeLists.txt 的 add_executable/add_test/compile_options 三段);主代理必须收口时逐段核对。

## D2D 与重采样实测裁定(2026-11-22)
- **D2D 呈送在 1:1 小脏区场景无收益且更慢**(gdi present mean 0.325ms vs d2d 1.093ms,3.4x):每帧 CopyFromMemory CPU→GPU 上传 + EndDraw Present 往返压不过驱动优化的 BitBlt/StretchDIBits。RTSC_RENDER 默认必须保持 gdi;D2D 代码保留为可选开关。若将来要 GPU 缩放收益,走 D3D11 纹理采样 + DComp,而非 D2D DrawBitmap 全量上传。
- **D2D 颜色格式**:surface 是 RGBA8888 => DXGI_FORMAT_R8G8B8A8_UNORM;连接栏 GDI 叠加 DIB 是 BGRA => DXGI_FORMAT_B8G8R8A8_UNORM。混用即红蓝互换。GDI-compatible render target 不接受 R8G8B8A8(0x88982F80)。
- **禁止用 GetPixel 验证 D2D 输出**:帧在 DXGI swap chain,窗口 DC 读回的是其后方内容(实测得到 174,142,207)。D2D 正确性必须用结构守卫或离屏位图。
- **混合轴重采样(一轴放大/1:1 + 一轴缩小)必须走单 tap 轴专用路径**:放大轴每目标像素仅 1 个满权 tap,因子在精确平均中约去,分母从 sw*sh 降到 sh,可用 uint32 累加。真机 1280x1024->1904x1021 render 16.69->6.46ms(-61.3%)。恒等式 
ound_half_up(sw*A, sw*sh) == round_half_up(A, sh) 已穷举 4.94 亿组无反例。
- **不要为此加 SIMD**:消融显示竖直累加仅占 0.2/6.35ms、除法 0.76、gather 0.19,整文件 /arch:AVX2 也只快 ~5%,不值 CPUID 分派风险。
## 主窗口视觉主题(2026-11-22)
- 主窗口深色化与对话框同源:src/ui/window_win32.cpp ApplyDarkFrame() 调 DWMWA_USE_IMMERSIVE_DARK_MODE(20)/CAPTION_COLOR(35)/TEXT_COLOR(36)/BORDER_COLOR(34)/WINDOW_CORNER_PREFERENCE(33),**所有返回值必须忽略**(旧 Windows 静默降级)。
- 圆角策略必须经纯函数 UseRoundedCorners(bool maximized, bool fullscreen)(src/ui/win32_frame_theme.h,无 windows.h 以便单测):!maximized && !fullscreen。最大化/全屏占有整条屏幕边缘,圆角会裁掉桌面角落。全屏切换后必须重新 ApplyDarkFrame。
- 连接栏配色与对话框必须一致:底色 RGB(0x1E,0x1F,0x24) 对应对话框 kRgbBackground=0x1E1F24(**0x1E1F24 是 RRGGBB,RGB(r,g,b) 顺序别写反**);按钮底 RGB(0x2A,0x2A,0x2A)。PaintConnectionBar 与 PaintConnectionBarToDib 两条路径必须同色,否则每次 resize 闪色。
- 菜单深色用 MENUINFO(fMask=MIM_BACKGROUND|MIM_APPLYTOSUBMENUS);画刷必须在销毁时 DeleteObject 并置空(幂等),否则每次建菜单泄漏一个 GDI 句柄。
## UI 体验批772-775(2026-11-22)
- **光标重影**:远端光标已由 DrawCursor 合成;Win32 客户区必须处理 WM_SETCURSOR,HTCLIENT 时 SetCursor(nullptr) 隐藏本地箭头,非客户区/连接栏 return false 交 DefWindowProc。纯函数 HideLocalCursorForHit(hit,over_bar) 可测。
- **DPI**:入口必须 earliest 调 SetProcessDpiAwarenessContext(PER_MONITOR_AWARE_V2)+回落 SetProcessDPIAware;远程画面 client rect/DIB/present **必须保持 1:1 物理像素**(缩放会重采样破坏精确契约),只换算连接栏等 UI 元素。纯函数 ScaleForDpi=(v*dpi+48)/96 round-half-up,int64 防溢出,dpi<=0 回落 96。
- **拖放文件上传**:复用 cliprdr 文件剪贴板(路径 A),不做新协议。WM_DROPFILES→DragQueryFileW→MakeHdropBytes(DROPFILES 头 pFiles=20/fWide=1 + UTF-16LE 路径 + **结尾双 NUL**,缺双 NUL 解析失败)→Clipboard::write(kCfHdrop)→OnLocalClipboardChanged→SendFormatList。rdpdr/[MS-RDPEFS] 无客户端主动写远端方向(路径 B 不可行)。
- **测试纪律(用户强制)**:单轮只跑单套件(<30s),全量 ctest(92-117s)只在收尾跑一次。
- **子代理纪律**:完成必须用 relay 目标 parent 发完整报告正文,只说"已完成"不算。
## 菜单结构(2026-11-22)
- mstsc 式三大菜单:连接(C)/查看(V)/帮助(H)。断开=kMenuDisconnect→Close()(关窗口=结束会话),本栈无会话保持能力。**不加重新连接菜单**:重连是渲染循环内状态机(main.cpp:2836 reconnect_schedule),从菜单触发不安全。
- 测试纪律(用户强制):单轮只跑单套件(<30s),全量 ctest(92-117s)只在收尾跑一次。
## 网络阶段基础层(2026-11-23)
- 并行写域互斥成功:P2P 独占 src/net/p2p/**,中转独占 src/net/relay/**,CMake 由主代理统一收口(两个 STATIC 库 + 两个测试目标),ctest 101→103。
- P2P 地基:STUN RFC5389 Binding + XOR-MAPPED-ADDRESS(key=magic cookie+txid,**端口也要 XOR** kStunMagicCookie>>16)、NAT 五类判定、P2PSession 状态机(不跳 Punching)、MultiUdpSocket seam(SendTo/ReceiveFrom/local_endpoint)。跨 NAT 真实打洞/信令/TURN/DTLS 未实现(W5)。
- 中转地基:RelaySession 双向泵(可注入 Transport)、SessionMap 双向映射(带 mutex,重复 id 必须拒绝不覆盖)、IsIdleTimedOut 边界含等号(>=)、RelayFrame 编解码(长度上界校验**不可删**,删了越界崩溃)。真实公网部署/鉴权/RDGSP 兼容未实现(W5)。
- **教训**:子代理用手动 cl.exe 编译可能不触发 CMake /W4 /WX 的警告(如 sscanf C4996),主代理必须自己用 CMake 构建复验。
## 公网 STUN 接通认知(2026-11-23,批781)
- **真实公网出口**:api.ipify.org=141.11.193.196;stun.l.google.com DNS=74.125.250.129;UDP 19302 Binding Request 真实往返成功,XOR-MAPPED 解出 141.11.193.196:临时端口(与 HTTP 出口一致)。探针:C# Socket + STUN 头 0x0001/cookie 0x2112A442 + 12B txid,解析 attr 0x0020。
- **STUN 客户端结构**:ConnectUdp(host,local_port,port) + StunMessage::MakeBindingRequest + Send/Receive 往返 + 2 次指数退避(max 1600ms);I/O seam 注入 recv/send 使逻辑可离线测;live 探针用 RTSC_STUN_LIVE=1 门控,**不进默认 ctest**(无网络环境不失败)。XOR 解码端口必须 ^ kStunMagicCookie>>16(54321→62755 变异红证)。
- **LASTEXITCODE 陷阱**:cmake --build ... | Select-String 管道会让 \ 取到 Select-String 状态(此处 -1),非构建结果;正确做法=*>&1 | Set-Content 日志 后取 \(实测 Debug 真值 0)。
## 传输层接入 GUI(2026-11-23,批783)
- **统一 transport 工厂**:CreateSessionTransport(relay/gateway/direct) 单一分叉点,首连与重连必须同源调用,禁止各写一份(历史上有重复实现漂移风险)。relay 路径=OpenRelayTransport(relay_host,relay_port,target_host,target_port,session_id)。
- **relay 客户端协议**:TCP 连 relay → 发 1 个 RelayFrame(kConnect,payload="host:port") → 之后裸字节双向透传,与 rtsc_relay_server 对称。host 必须拒 ':'/空白/控制符(否则服务端单冒号切分会错位),port 1..65535,编码长度 < kMaxConnectTargetBytes(257)。
- **真机验证方法**:起 rtsc_relay_server --port N,再 rtsc_gui --tls-insecure --relay=127.0.0.1:N <target> <port> <user> <pass>,看 stdout 出现 "relay ... (server-relay byte forwarding)" + "session active" 即全链路通。
- **变异纪律**:变异体必须可编译;改坏仍绿=假测试必须补断言重写;改源后删 .obj 强制重编(否则陈旧 obj 给出上一变异的症状)。
## 批784 P2P 公网信令+打洞认知(2026-11-23)
- **信令**:SignalExchange 封装 SubmitOurCandidate/PullPeerCandidates/PullBestPeerCandidate；SignalTransport 注入 seam（SubmitCandidate/PullPeerCandidates），测试用 mock；ValidateCandidate：session_id 非空、host 非空且可打印 ASCII、port 1..65535、候选文本"kind:host:port"≤ kMaxCandidateTextBytes=256 字节。
- **打洞**:HolePunch 可注入 PunchSocket（SendTo/ReceiveFrom/local_endpoint/Close）+ ClockNow + OnPunchResult；阶段机 Idle→Punching→Heartbeating→Done；每候选最多 max_attempts 个打洞包、min_gap_ms 节流、response_window_ms 响应窗；收到 peer 打洞帧且已发出即 Connected，窗耗尽且无候选即 Failed。NAT 类型 ClassifyNat 结果当前未影响重试计划（首版按端点独立调度）。
- **STUN 候选**:来自批781 DiscoverPublicEndpoint（stun.l.google.com:19302 → 141.11.193.196:临时端口，RTSC_STUN_LIVE=1 门控 live，默认 ctest 离线）。
- **变异纪律**:M1(关 port 守卫)、M2(收包未 sent 也 Connected)、M3(关候选长度守卫)各自全红→还原全绿，均已主代理亲手重现。
## 批785 中继多会话并发+鉴权认知(2026-11-23)
- **鉴权**:ServeClientWithAuth 读第一个 RelayFrame 要求 type==kAuth，payload "token:<token>"；--auth-token 为空时接受任意（向后兼容）；否则 token 必须 == auth_token 且长度 ≤ kMaxAuthTokenBytes=256，失败返回 kDisconnect 帧并关闭连接，不调用 ConnectTcp。
- **会话表**:SessionTable（session_id→SessionHandle）线程安全：Insert(拒绝重复 id)/Find/Erase/ListSessions/CloseSession/析构时关闭全部剩余句柄。ServeClientWithAuth 在泵结束后 Erase+delete，异常路径 Close+释放，无泄漏（通过 ServeThread 先取 active_sessions 指针再 delete ctx 避免使用后释放）。
- **并发**:RunConcurrentServerLoop Accept 循环，每连接 spawn std::thread 运行 ServeClientWithAuth，原子 active_sessions 计数，--once 映射为 max-clients=1。
- **帧**:FrameType 新增 kAuth=4，DecodeRelayFrame 类型上界改为 kAuth。
## 批788 M1 补强(2026-11-08):假测试修正(改坏仍绿→真翻红)
- 症状:批788 M1「TLS 握手失败未拒绝」变异未翻红,一度怀疑实现。
- 根因(覆盖缺口而非等价变异):原测试 relay_batch788_auth_rejects_expired_token 只注入 ScriptedTransport(伪造 net::Transport 底层),从不构造 TlsTransportAdapter,更不注入伪造 rtsc::tls::TlsTransport;被测判定在两条互不相交的对象上,变异天然不可观测=假测试(第16条)。
- 修复:tests/test_relay_server_multi.cpp 新增 FailingTlsTransport(伪造 rtsc::tls::TlsTransport,Handshake() 返回 kProtocolError)+ 用例 relay_batch788_m1_tls_handshake_failure_latches_and_rejects,断言 adapter->Handshake()==false、last_error().terminal()、status==kProtocolError、Read()==-1、Write()==false。
- 变异复验:M1 把 EnsureHandshake 的 if(!err.ok()){...return false;} 改 
eturn true; → 测试翻红(:560 !adapter->Handshake(),EXIT=1);恢复后 14/87/0 EXIT=0。无残留。
- 单套件 Release/Debug 均 14 tests/87 checks/0 failing;C0 双配置零错误零警告;收尾 ctest 108/108 passed。
- 判据(可复用):判定「某变异未翻红」前必须先确认被测代码路径真的进入测试——注入的 seam 与被测判定若在不同对象上,变异不可观测,属覆盖缺口,不是等价变异。
- 编译坑:CHECK_EQ 禁用于 bool(无 std::to_string(bool));mock override 须逐字匹配基类(const/noexcept);unique_ptr<net::Transport> 写全限定 rtsc::net::Transport;勿重复 main()。
## 批790(2026-11-24):orders 必须按变化矩形重绘 + GDI 真双缓冲
- **判据:orders 不是"不可定位矩形"的。** 每个 primary order(DstBlt/OpaqueRect/ScrBlt/PatBlt/MemBlt/Mem3Blt)都带 n_left/n_top/n_width/n_height;OrderEngine 解析时即可裁剪到 surface 并集,回传给 graphics 标脏。此前 graphics.cpp 注释"orders are not rect-addressed"是错误假设,导致每次 orders 更新整屏重绘(dirty 恒 1280x1024),这正是"闪烁/性能差"的根因之一。
- **判据:has_dirty=false 必须由调用方 coarse 兜底。** 三种场景不发布矩形:truncated / failed>0 / unknown_order_type(无法界定变更范围),此时 graphics 仍 mark_all_dirty();palette、缓存缺失 MEMBLT 同理。区域与整屏不是二选一,而是"能界定就区域,不能界定才整屏"。
- **判据:RenderTo(dst,dirty) 已按 dirty 裁剪**,所以只要标脏正确,合成/上传自动只处理变化区——标脏是唯一权威入口,合成层无需改。
- **判据:GDI 双缓冲必须有 front/back 交换语义。** PresentRect 写 back→swap→WM_PAINT 读 front;RecreateBitmap 必须"先建新两块→再删旧块→逐行搬移旧帧",顺序错会 UAF(旧句柄已删仍读 bits)或行距错配越界(Resize 先换 surface,复制上界须用旧几何)。单一 DIB 就地转换只是内存 DC,不是双缓冲。
- **判据:变异体编译失败=无效红。** std::min(int, unsigned) 重载不匹配导致 BUILD_EXIT=1,测试跑旧二进制仍报全绿;必须让变异体编译通过(BUILD_EXIT=0)后看断言红。此坑本会话第 N 次(recover:变异写法保持类型一致)。
- **判据:崩溃式红 ≠ 断言红。** 删 swap 后 WM_PAINT 读到错误 bitmap → unhandled-seh EXIT=3,虽被捕获但不便归因;优先补"可归因的断言红"(结构守卫应在真实窗口创建前检查 swap 存在性)。
## 批791(2026-11-24):服务器模式可用 + 首个真实缺口是"无诊断"
- **判据:服务器端握手失败必须打印步骤名。** RdpSession::Run() 九个 Do* 每步 return false 均静默(src/server/server.cpp:882),任何凭据不匹配/协议错误都表现为"莫名断连"。加 LogStep 后,一次实测立即显形 CredSSP error: unknown account(credential_lookup 域不匹配:服务器默认域 NTDEV vs 客户端 DOM)。
- **判据:GUI 位置参数序 = host port domain user pass width height backend(backend=args[7])。** PowerShell 传空串 domain 会被吞导致后续参数左移、报 "invalid height: 'win32'"。测试必须用非空占位填满中间位置(discover 已有同类教训)。
- **实测基线(可复用)**:
tsc_server_host --port P --user u --domain DOM --password p + 
tsc_gui --tls-insecure 127.0.0.1 P DOM u p W H win32 --seconds N → session active;画面非黑;rdpdr/clipboard 双向。双客户端并发实测两会话统计独立(多用户可用)。
- **音频并非客户端缺陷**:真机 udio: backend unavailable 实为 sink->ok()=false,因 192.168.1.7 不发 rdpsnd(server_formats=0 wave2=0);GUI 侧 CreateWaveOutSink 路径正确(main.cpp:1837-1846)。判定"客户端缺口"前必须先确认对端是否发送该通道数据。
- **未固化偶发崩溃**:Release rtsc_gui 带 --ui-debug-port + CDP 请求偶发 0xC0000005 @ rtsc_gui+0x506C1(HTTP 服务线程 mov rax,[rdx] rdx=0);Debug/cdb 附加下不复现(竞态特征);PendingCommandQueue 栈帧孤儿路径已有测试(test_ui_debug.cpp:289-312),已排除该已知路径。验证方法=生成 /MAP 或 Release+PDB 重建后 cdb -cf 脚本打栈。按 G4b 已换向,不在符号化上继续投入。
## 批792(2026-11-24):定位并修复"重连重建失败→空 transport 崩溃"(真实缺陷,非偶发)
- **判据:会话循环中 transport 为空时必须终止循环,禁止 continue。** main.cpp 重连分支 	ransport.reset() 后 CreateSessionTransport 可能返回 nullptr;旧代码该分支用 continue,回到循环顶部无条件 client.Pump(*transport,...) → 解引用空 unique_ptr。
- **证据链(可复核)**:
  * [BASH] Debug PDB + llvm-symbolizer: x1400f8e10 → 
tsc::client::Client::Pump @ client.cpp:369。
  * [BASH] cdb .ecxr; u @rip:崩溃指令 mov rax,qword ptr [rax]（前一指令 mov rax,[rsp+4118h] 得 0；rax=0），随后 mov rax,[rax+8] 虚调用、mov r8d,4000h(16KB buf)——即 	ransport.Read(buf,16384) 的虚分发，transport 为空。
  * [BASH] Release 同点 RVA 恒 rtsc_gui.exe+0x506C1(dumpbin 反汇编 VA 0x1400506C1 同指令),四次 dump 一致。
  * [BASH] 真机对照:旧版(备份 pre-b792-reconnect-guard-main.cpp.20261124-204106)+服务器 --seconds 8 + GUI --seconds 40 → [crash] rtsc_gui: unhandled-seh;新版同场景 → 打印 
econnect: transport rebuild failed 后干净退出(EXITED,无 dump)。
- **修复**:main.cpp:2911 分支 continue→reak + 说明注释。改动最小(仅该分支)。
- **TDD 闭环**:红=新增 gui_reconnect_transport_rebuild_failure_breaks_the_loop(tests/test_connection_dialog.cpp,结构守卫,惯例同 connection_dialog_main_keeps_cli_direct_connect);变异 break→continue 后测试 1 failing/2 failed checks(全红);恢复后 19 tests/113 checks/0;C0 Release+Debug 零警;全量 ctest Release **108/108 passed 84.98s**。
- **同型排查**:Reconnect 失败分支(2923)同样 continue,但此处 transport 非空(重建已成功),Pump 安全——非同类缺陷,按 C7 不动。CDP 路径 3191/3496 的 *transport 因 2911 break 已封闭循环体,不再可达。
- **元约束**:未重启物理机;未 git checkout/reset/restore;GUI 均 --seconds 有界。
## 批793(2026-11-24):TLS/CredSSP 下应用 PDU 必须包 MCS Send Data(输入注入失效根因)
- **判据:post-active 应用 PDU(fast-path input)在两种安全模型下都必须包成 MCS Send Data Request(I/O channel)。** 对端用 McsSendData::parse 解帧后才取 sd.user_data;裸 PDU 直接 parse 失败被静默丢弃。
- **证据**:[BASH] 修复前真机 CDP input → GUI input_events_sent=1,服务器 input_injected=0 malformed_pdu=0 unknown_event=0(解码器根本没收到);[READ:src/security/connection_driver.cpp:511-523] 旧 TLS 分支 
eturn security_ ? security_->SendPdu(pdu) : pdu; 未包 MCS,而 standard_rdp_ 分支与 SendChannelPdu 都包了 → 三处不一致。
- **修复**:SendApplicationPdu 统一走 build_request(user_channel, io_channel_id_, pdu);无 security_ 时回退明文 MCS(与 standard_rdp_ 无加密对称,测试依赖此历史行为)。
- **TDD 闭环**:红=tls_application_pdu_is_framed_as_mcs_send_data(结构守卫)+ 既有 client/security 用例转红;变异(退回裸发)→全红;恢复→绿。C0 双配置零警;全量 ctest Release **108/108 passed**。
- **真机复验**:注入 key 后服务器输出 session active: key event forwarded 且 input_injected=2(含窗口 mouse 1 + 注入 key 1),修复前恒 0。
- **连带修正的旧契约测试**(断言裸 PDU,与正确设计冲突,按需求更新):test_client.cpp client_send_input_reports_encoded_flag / client_send_input_without_flag_keeps_old_contract / client_send_sas_and_pause_write_the_expected_pdus / client_send_input_uses_slow_path_without_fastpath_capability;test_security_layer.cpp connection_driver_sends_application_and_channel_pdus_over_tls。新增 test-only 钩子 ConnectionDriver::SetChannelIdsForTest(user,io)(必须同步 machine_.state() 与私有缓存 io_channel_id_,否则不生效——这是本轮踩到的坑)+ ConnectMachine 非 const state() 访问器。
- **教训**:私有缓存(io_channel_id_)与 machine state 双写点必须同步;测试钩子只改一处会静默失效。判定"输入未到达"必须先读服务器侧解码计数器(malformed/unknown),而非只看客户端 sent 计数。
## 批794(2026-11-24):未实现 GDI 订单缺诊断 → 残留不可见
- **判据:Unimplemented 主订单必须可计数,与 parse failure 分开。** OrderEngineResult::unsupported 长期只被测试消费(order_engine.cpp:439/500/522 累加),产品路径 graphics.cpp 从不读取 → 该订单不绘制且 has_dirty=false,受影响区块残留,但与"远端静止"完全无法区分。
- **证据**:[BASH] 全库搜索 unsupported 仅 order_engine 三处 ++ 与 test_order_engine/test_orders 断言;graphics.cpp:501-508 只处理 applied/failed/truncated/unknown_order_type。[READ:include/rtsc/client/graphics.h] 原无对应 getter/字段。
- **修复**:GraphicsPipeline 新增 unsupported_order_count_(uint64_t,单调)+ getter;graphics.cpp:499 累加 r.unsupported;GUI 摘要行经 GraphicsUpdateCounters.orders_unsupported 输出 orders_unsupported=N(diag_format.h/.cpp + main.cpp:3837)。
- **TDD**:红=graphics_counts_unsupported_orders_separately_from_parse_failures(先编译失败,getter 缺失)与 diag_graphics_update_line_exposes_unsupported_orders;绿后 156/1518/0 与 40/199/0;变异(删除累加)→ graphics 单测红,恢复→绿。C0 Release+Debug 零警;全量 ctest **108/108 passed**。
- **副产物修正**:test_diag_format 旧用例的 9 字段初始化列表需补第 10 字段(新字段插在 palette 前),否则整串断言位移失败。
- **结论边界(未验证)**:真机 test-pattern 桌面以位图更新为主,未触发非零 unsupported;新计数器为 0 属预期。触发面=服务器发 MEMBLT/Mem3Blt 无缓存项、PatBlt hatched/缓存画刷缺失等变体。
## 批795(2026-11-24):许可阶段不可观测("会话未起来"与"许可被拒"不分)
- **判据:licensing 状态必须可从客户端读取并进入会话摘要。** LicensingMachine 一直持有 state()(phase/error_code/error),但全库无产品路径读取它(connection_driver.cpp:303 创建,仅 RoutePostConnect 内部使用)→ 对端要求 CAL 而客户端拒绝时,操作员只看到连接失败,无法定位。
- **证据**:[BASH] 全库搜 licensing_-> 仅 connection_driver.cpp 内部;[READ:include/rtsc/proto/licensing_machine.h:88] const LicenseState& state() const。
- **修复**:ConnectionDriver::licensing_state()(machine 未创建返回 nullptr,语义已注释);GUI 摘要经新增 LicenseDiagCounters/FormatLicenseLine 输出 license: phase=... error_code=0x... error=...(十六进制 strip 前导零,同 FormatGatewayLine 惯例)。
- **TDD**:红=diag_license_line_reports_phase_error_and_done + connection_driver_exposes_the_licensing_state;变异(getter 恒 nullptr)→ security 单测红;恢复→绿。C0 Release+Debug 零警;全量 ctest **108/108 passed**。
- **真机复验**:GUI 摘要现输出 license: phase=done error_code=0x7(0x07=STATUS_VALID_CLIENT,本服务器不发 CAL 的预期值)。
- **副产物**:诊断字段命名沿用既有 style(小写下划线 + 0x hex)。
## 批796(2026-11-24):连接失败路径丢失许可诊断(批795 的局限)
- **判据:Client::Connect() 失败时也必须报告 license 阶段。** 该失败分支(main.cpp connection failed: 后 
eturn 1)跳过整个会话摘要块,而"服务器要求 CAL 被拒"恰恰是会话永远起不来的首要原因 → 批795 加的 license 行在最需要它的场景不可见。
- **证据**:[READ:main.cpp:2093-2096] Connect 失败即 return;[BASH] 真机无服务器时仅 connect failed,无 license 行(此时 machine 未创建,ls==nullptr 正确)。
- **修复**:失败分支内补 FormatLicenseLine(ls==nullptr 时静默);新增结构守卫测试 connect_failure_path_reports_the_license_phase(读 main.cpp,断言失败点到 return 1 之间存在 licensing_state() 调用)。CMake 为 rtsc_diag_format_tests 补 RTSC_SOURCE_DIR(此前无,结构守卫读源码需要),并加 <fstream>/<iterator>。
- **TDD**:红(
eport < ret)→绿→变异(删除报告块)红→恢复绿。C0 Release+Debug 零警;diag_format 42 tests/208 checks/0;全量 ctest **108/108 passed 85.78s**。
- **边界(未验证)**:TCP 层失败(TCP connect refused)时许可机尚未创建,故无 license 行——这是正确的(无许可阶段可报);需 TLS 握手成功后的许可拒绝才触发,已由 test_licensing_machine 的 kFailed/error_code 单元用例覆盖机器级行为。
## 批797(2026-11-25):WASAPI loopback 采集后端 + 捕获健康可观测
- **目标**:把 audio_source.h:4-9 预留的 "future WASAPI loopback backend" 落成实现,使自建服务器能"在此计算机上播放"(mstsc 语义)。
- **权威依据**:[MS-Learn] Loopback Recording/AUDCLNT_STREAMFLAGS_LOOPBACK=0x00020000(仅共享模式+渲染设备)/IAudioCaptureClient(GetBuffer↔ReleaseBuffer 同线程,返回码 AUDCLNT_S_BUFFER_EMPTY、*_E_DEVICE_INVALIDATED、*_E_OUT_OF_ORDER)。
- **接入面**:新 src/audio/wasapi_loopback.cpp(整文件 #if defined(_WIN32),否则 Linux gate 断言 windows.h 为零会破);CMake 把 rtsc_audio 加该源 + ole32,并链入 rtsc_server_host;tools/rtsc_server/main.cpp 新增 --audio wasapi(仅 Win32 暴露),启动预检失败打印 UNAVAILABLE 并保持静默(禁止静默降级)。
- **两个真实缺陷(真机定位,非推理)**:
  1. GetMixFormat 返回 tag=65534(WAVE_FORMAT_EXTENSIBLE)+float32,原可用性检查只认 tag==1/3 → 误判不可用。修法:读 SubFormat GUID。**偏移是 24,不是 sizeof(WAVEFORMATEX)-sizeof(WORD)**(独立探针实测:前者 Data1=0x00000003=IEEEFLOAT,后者=0x00200016 垃圾)。
  2. mix_format_ = *mix 只拷固定 WAVEFORMATEX(18B)截断 cbSize 扩展 → Initialize 报 0x88890008(AUDCLNT_E_UNSUPPORTED_FORMAT)。修法:整块保存 sizeof+cbSize 到 vector。
- **可观测性(C9 同型)**:AudioCaptureSource::Stats{start_failed,device_lost,rejected} + RdpsndServer 快照 + RdpsndCounters/诊断行 capture(...)。发现并修正"Start() 失败分支只快照 start_failed 而丢弃另两道"的真实缺口(红证)。
- **TDD/变异**:红(映射丢车道)→绿;M1 偏移改错=真机 UNAVAILABLE;M2 去平台守卫=结构守卫 3 checks 红;M3 删主机装配=2 checks 红;均恢复绿。
- **真机端到端**:--audio wasapi + 系统 Beep 声源 + GUI 客户端 → wave2=1 played=15360 received=yes,选中 48000 Hz 2 ch 16-bit PCM(float32→int16 转换路径真实送达)。
- **验证**:C0 Release+Debug 零警;audio_source 4/32/0;server_diag_format 15/132/0;rdpsnd_server 29/490/0;rdpsnd_client 32/168/0;全量 ctest **108/108 passed 92.25s**。
- **未验证**:多声道引擎格式(>2ch 直接 fail-closed)、设备失效后自动重建(刻意不做,交上层策略)、麦克风/摄像头重定向(反方向,另批次)。
## 批798(2026-11-25):RDPEAI 音频输入协议层 + rdpdr 音频输入设备宣告
- **定位**:麦克风重定向=客户端→服务器方向,与 rdpsnd(批797)反向;承载=drdynvc 动态通道 "AUDIO_INPUT"+[MS-RDPEAI] SNDIN_* PDU。本批切片=proto 编解码内核+rdpdr 设备面(可单测可变异);通道接线/采集汇另立批次。
- **权威依据**:[MS-RDPEAI] v20240423 rev17 2.1/2.2.1/2.2.2.1/2.2.2.2/2.2.2.3:MessageId{1..7};Version∈{1,2};Formats 的 cbSizeFormatsPacket 服务端→客户端任意须忽略、客户端→服务端必须=整包减 ExtraData;客户端格式列表必须是服务端列表子集(3.2.5.1.5);AUDIO_FORMAT 复用 [MS-RDPEA] 2.2.2.1.1。
- **新增**:include/rtsc/proto/rdpei.h + src/proto/rdpei.cpp(12 用例/47 checks:SNDIN 全部 7 类 PDU round-trip、版本白名单、长度一致性、cbSize 单向校验、子集判定、frame_bytes);rdpdr 侧 DeviceType::kAudioInput=3 / proto kRdpdrDtypAudioInput=0x10 / BuildDeviceListAnnounce 分支 / OnCreate fail-closed。
- **同型排查(C9)发现真实缺口**:OnCreate 只分流 printer/serial,音频输入设备会落入文件系统分支——若 local_root 恰好可解析,服务器 CREATE 麦克风路径会被回 SUCCESS 并分配句柄。已加 fail-closed(kStatusNotSupported)并配红证。
- **变异反证**:M4 移除 OnCreate 门→io_status=0 且 open_file_count=1(红);M5 移除版本白名单→InvalidVersion 断言红;M6 移除 cbSize 校验→客户端方向断言红;M7 移除 DTYP 分支→宣告用例红。均恢复绿。
- **TDD 失误记录**:测试首版断言用 Sub(*rsp) 直接喂 RdpdrDeviceIoCompletion::parse,漏剥 rdpdr PDU header(偏移错位读出 ACCESS_DENIED=0xA),实际实现早已正确;改为先 RdpdrPdu::parse 再取 pdu.data 后通过。教训:断言路径必须与被测发送路径逐层对称。
- **验证**:C0 Release+Debug 零警;rdpei 12/47/0;rdpdr 168/1580/0;audio_source 4/32/0;server_diag_format 15/132/0;rdpsnd_server 29/490/0;server_rdpdr_e2e 7/147/0;全量 ctest **109/109 passed 113.79s**(新增 rdpei 套件)。
- **未验证**:真实宿主对 AUDIO_INPUT 通道的请求(需 Windows RDPEAI 对端);麦克风采集数据通路(通道接线+WASAPI 采集设备+录音汇,后续批次);摄像头(RDPEV,另立)。
## 批799(2026-11-25):RDPEAI 客户端通道处理器(麦克风重定向第二步)
- **定位**:承接批798 proto 层,实现 RdpeiClient(drdynvc "AUDIO_INPUT" + [MS-RDPEAI] 状态机),与 RdpUsbClient 同构(IDrdynvcListener+CreateChannel)。
- **新增**:include/rtsc/channel/rdpei_client.h + src/channel/rdpei_client.cpp;CMake rtsc_urbrdc 加源、新 rtsc_rdpei_client_tests(8 tests/59 checks)、add_test(rdpei_client)。
- **接口**:IAudioCaptureDevice{Supports/Open/Close/Read/ok}(客户端麦克风,与 audio::AudioCaptureSource 服务器侧系统混音区分);IRdpeiDataSink{OnAudio};状态机 kIdle→kAwaitChannelCreated→kReady→kStreaming。
- **协议要点(测试锁定)**:Start 仅在 transport->ready() 后创建通道(否则 CREATE 被服务端拒);Version 回 min(对端,kMaxVersion=2) 且**首帧决定**(v1 对端不得被告知 v2,因 v1 无 FormatChange);Formats 回**双侧子集**(服务端列表 ∩ device.Supports());Open.initialFormat 越界必须回失败 HRESULT(E_FAIL)且不分配流;数据时序 DataIncoming→Data,块长=FramesPerPacket×frame_bytes,不足一帧计 dropped;Close/Reset 幂等并停采集。
- **两处由红证逼出的设计修正**:①原 BuildClientFormats 仅按 format_tag 过滤(无设备能力依据)→ 补 IAudioCaptureDevice::Supports(),否则子集断言必失败;②FakeDevice 块长需≥FramesPerPacket×frame_bytes(否则 Poll 静默丢弃,数据用例失败)。
- **变异反证**:M8 移除 Open 越界校验→越界索引崩溃(unhandled-seh);M9 移除 DataIncoming→data_incoming==data 断言红;M10 Supports 恒真→子集断言红(got 2 want 1);M11 Start 不查 ready()→提前 CREATE 断言红。均恢复绿。
- **验证**:C0 Release+Debug 零警;rdpei_client 8/59/0;rdpei 12/47/0;rdpdr 168/1580/0;rdpusb 131/709/0;audio_source 4/32/0;diag_format 42/208/0;全量 ctest **110/110 passed 112.30s**(新增 rdpei_client)。
- **测试夹具陷阱(已记录 discover)**:入站须构造 CHANNEL_PDU_HEADER+FIRST|LAST 帧(flags=0 被视为中间块而丢弃);caps v2/v3 请求为 12B(v1 为 4B);FindForChannel 须排除 CAPS chunk 并按 cmd 过滤,小消息走 kData 而非 kDataFirst。
- **未验证**:真实 Windows 服务端发起 AUDIO_INPUT(Open 由宿主驱动);真实麦克风采集(WASAPI 输入后端);录音汇(本批只到 sink 计数)。
## 批800(2026-11-25):RDPEAI 通道关闭后重连(C9 同型缺陷修复)
- **定位**:承接批799;既有 rdpei 客户端测试只覆盖 Reset 幂等,未覆盖服务端 DYNVC_CLOSE。
- **红证**:新用例 
dpei_client_channel_close_stops_capture_and_allows_restart——通道关闭停采集+同 handler 重启必须重建通道并重开设备。
- **真缺陷(C9)**:RdpeiClient::OnChannelClosed 未清 started_,导致 Start() 被 if (started_) return; 挡住,重连后永不再发 CREATE。同型实现 RdpUsbClient::OnChannelClosed(src/channel/rdpusb_client.cpp:157)显式清 started_ 并注释"a client reused after a reconnect must be able to open a new channel"——本条为漏抄同型处理。
- **修复**:src/channel/rdpei_client.cpp OnChannelClosed 补 started_ = false;(与 rdpusb 同型);诊断计数保持不变(Reset 仍清零)。
- **变异 M12**:移除该行→5 项断言全红(第二 CREATE 缺失);恢复→9 tests/72 checks/0 failing。
- **夹具陷阱(已记 discover)**:①AcceptCreatedChannel 只清 sent.chunks、不清 transport.open_channels_,旧 id=1 残留致 FindForChannel(2) 误判;②FindForChannel 返回**最后**匹配(非首条),重启后旧 CREATE 仍被扫到;③CreateChannel 只登记 pending_、不覆盖已 open 的 id;④	ransport.ready() 只反映 caps_done_,通道 CLOSE 不清 caps,故重启无需重发 CAPS(真实重连由 transport 重建负责)。
- **验证**:C0 Release+Debug 零警;rdpei_client 9/72/0;rdpei 12/47/0;drdynvc 26/259/0;rdpdr 168/1580/0;rdpusb 131/709/0;全量 ctest **110/110 passed 107.34s**。
- **未验证**:真实 Windows 服务端发起 DYNVC_CLOSE 后的重连序列(需宿主 RDPEAI 对端);WASAPI 输入采集后端仍未做。
## 批801(2026-11-25):RDPEAI 客户端畸形帧诊断路径覆盖
- **定位**:承接批799/800;既有测试未覆盖 OnMessage 的两条畸形分支(非法 Version、角色倒置 PDU),而这两条是诊断车道 malformed_pdu_count 的唯一来源。
- **新增用例**:①
dpei_client_counts_unsupported_version_as_malformed(v=3 → malformed+1、version_count+0、不回 Version、后续 v2 仍正常);②
dpei_client_counts_server_bound_pdus_as_role_inversion(DataIncoming/Data → malformed 递增、data_* 计数不变)。
- **变异**:M13a 去 Version 解析失败的 ++malformed → 2 断言红;M13b 去 default 分支 ++malformed → 2 断言红;均恢复绿(11 tests/87 checks/0 failing)。
- **结论(非缺陷)**:两分支实现正确,本批为纯覆盖补强(无产品代码改动)。
- **验证**:C0 Release+Debug 零警;rdpei_client 11/87/0;rdpei 12/47/0;drdynvc 26/259/0;rdpdr 168/1580/0;rdpusb 131/709/0;audio_source 4/32/0;全量 ctest **110/110 passed 95.66s**。
- **过程偏差(已纠正)**:首次全量 ctest 因并行负载致 iew_scale_benchmark_budget 抖动失败(real 1.49x/0.997x 15.82ms > budget 9.00ms;单跑 7.58ms 通过);按 W7/G4b 不重试同一动作,改单独复跑该项(通过)+ 空闲态二次全量(110/110)。该 benchmark 为已知负载敏感项,已记 discover。
- **未验证**:真实 Windows RDPEAI 对端下的畸形帧行为(需宿主驱动)。
## 批802(2026-11-25):RDPEAI 客户端接线到会话层(Client seam)
- **定位**:批799/800 的 RdpeiClient 仅在单元测试中被构造,grep -r 'RdpeiClient|RdpUsbClient' 显示生产代码零构造点——功能开了也不工作,属真缺口。
- **新 API**(include/rtsc/client/client.h):SetChannelSender、InstallAudioInput(device,sink,channel_name="rdpei")、StartAudioInput()、audio_input_attached()/audio_input();kDefaultAudioInputChannelName。
- **实现**(src/client/client.cpp):DrdynvcClient(transport)+RdpeiClient(handler) 合为单元;入站经 driver_.SetChannelHandler(id)→transport.OnChannelData;出站经 FragmentChannelMessage 的 SendFn→channel_send_(id, chunk);重装时先清旧 handler 防双通道。StartAudioInput fail-closed:无 sender 或无静态通道 id 均返回 false。
- **依赖**:CMakeLists rtsc_client 增链 rtsc_urbrdc(否则 LNK2019 DrdynvcClient/RdpeiClient)。
- **测试钩子**:ConnectionDriver::DeliverChannelPduForTest / SeedStaticChannelsForTest(machine state 的 static_virtual_channels)。
- **假测试纠正(第16条)**:首轮 M14a/b/c 三处变异**全绿**——根因是 !sent.empty() 弱断言 + 夹具通道 id 非 0。补 fail-closed 用例并改精确断言(扫描 caps 响应 PDU:Cmd=Capability/Pad=0/Version=1)后,M14a(去 channel_id 校验)与 M14b(不注册 handler)转红;M14c(SendFn 不查 channel_send_)经分析为不可证伪冗余防御,保留(防护 std::bad_function_call),已记 discover。
- **过程陷阱**:① ConnectionDriver 不可复制,须 std::move;② 夹具 mcfg.channel_names={rdpdr,cliprdr,rdpsnd},用"rdpdr"才有 id;③ sent.back() 是 CREATE 而非 caps 响应(caps 在前),必须按 Cmd 扫描;④ test_framework 只有 CHECK/CHECK_EQ/CHECK_BYTES,无 REQUIRE_*。
- **验证**:C0 Release+Debug 零警;client 55/320/0;rdpei_client 11/87/0;security 30/213/0;view 71/7594/0;全量 ctest **110/110 passed 102.94s**。
- **未验证**:GUI(rtsc_gui)尚未调用 InstallAudioInput——真实前端仍未开启;真实 Windows 服务端 RDPEAI 对端;摄像头重定向(RDP 标准路径=USB RDPDR,非 RDPEV;RDPEV 实为 server→client 视频播放优化,已考据)。
## 批803(2026-11-25):GUI --microphone 接线(RDPEAI 前端可开启)
- **定位**:批802 加了 Client seam,但 rtsc_gui 未调用 → 真实前端仍不能开启麦克风重定向。本轮打通 CLI→驱动通道列表→Client seam→drdynvc 的完整链路。
- **正确性关键点**:GUI 已有 drdynvc 静态通道名常量 "drdynvc";批802 的 InstallAudioInput 默认 channel_name="rdpei" 与 GUI 不一致,**真实前端必然未附着**(ChannelIdForName 查不到→StartAudioInput fail-closed)。本轮在 mstsc_args.h 立 kAudioInputChannelName = "drdynvc",显式传入 InstallAudioInput,消除该隐患。
- **改动**:①mstsc_args.h/cpp:BuildStaticChannelNames/NeedsDynamicChannelTransport 增 microphone_redirect 形参(drdynvc 条目条件增 || microphone_redirect)+ kAudioInputChannelName;②main.cpp:--microphone[=true|false] 开关(默认 false,opt-in)、usage 行、MakeDriver 新增 microphone_redirect 形参并传给 BuildStaticChannelNames、会话内 InstallAudioInput+StartAudioInput(用 NoCaptureDevice+NullRdpeiSink,fail-closed)。
- **为何复用 drdynvc 而非新增静态通道**:一个客户端只建一个 DrdynvcClient 传输(GUI 已如此),新增第二条静态通道会要求服务端再分配一个 MCS 通道且无必要。
- **红证**:test_mstsc_args.cpp +1 用例(advertised/absent/unset 三态 + 与 NeedsDynamicChannelTransport 一致 + kAudioInputChannelName=="drdynvc");M15a(去 advertisement 条件)/M15b(去 transport gate 条件)均转红→恢复绿(23 tests/153 checks/0 failing)。
- **验证**:C0 Release+Debug 零警;rtsc_gui 冒烟: --microphone=maybe 拒绝(exit 2)、--help 含新行;mstsc_args 23/153/0;client 55/320/0;gui_send 4/68/0;rdpei_client 11/87/0;全量 ctest **110/110 passed 97.78s**。
- **过程陷阱**:变异时直接删参数用法会触发 C4189/C2220 未用参数警告(/WX 致命)致构建失败≠有效变异;须 (void)microphone_redirect; 抑制后再改判定。
- **未验证**:真实 Windows 服务端 RDPEAI 对端(需宿主发起 AUDIO_INPUT);真实麦克风采集后端(WASAPI eCapture 输入)——当前为 NoCaptureDevice,会话被告知无设备,不流任何数据。
## 批804(2026-11-25):RDPEAI 采集泵接入会话循环(Client::PumpAudioInput)
- **定位**:RdpeiClient::Poll() 只在 kStreaming 时发数据,但生产端无人调用——GUI 里通道能协商却永远静默(与"麦克风被静音"不可区分)。本轮补会话级泵。
- **改动**:①client.h/client.cpp:新增 PumpAudioInput()(仅 nullptr 守门;Poll 自身按 phase_==kStreaming 守门);②tools/rtsc_gui/main.cpp 会话循环 client.PumpAudioInput() 置于 Pump 之前。
- **红证**:test_client.cpp +2 用例:client_pumps_audio_input_when_attached(附着→完成 caps/create/Version/Formats/Open→pump→data_incoming/data 各 1)、client_pump_does_nothing_while_unattached。
- **变异**:M16b(去 Poll 调用)→2 断言红,恢复绿;M16a(去 attached 门)**不可证伪**(Poll 自身已守门,属 C12 冗余防御),已移除该门并记录理由,不为其造不可达用例。
- **夹具三陷阱(重要,已记 discover)**:①静态 MCS 通道 id 与 DVC 通道 id 是**两个命名空间**,DeliverChannelPduForTest 首参必须是前者,S NDIN PDU 内 channel_id 是后者;混用导致 handler 不命中而静默丢弃;②S NDIN 消息必须包成 static-channel chunk(CHANNEL_PDU_HEADER+裸 DVC PDU),裸 PDU 直投无效;③FindCreate 读 channel id 必须按 DynvcHeader.cb_id 宽度,固定 3 字节会误读(得 5587201)。
- **验证**:C0 Release+Debug 零警;client 57/330/0;rdpei_client 11/87/0;mstsc_args 23/153/0;gui_send 4/68/0;全量 ctest **110/110 passed 100.07s**。诊断残留已清(所有 std::printf diag 删除)。
- **未验证**:真实 Windows RDPEAI 对端;真实麦克风采集后端(WASAPI eCapture 输入)仍未实现(GUI 用 NoCaptureDevice)。
## 批805(2026-11-25):WASAPI 输入采集设备 + GUI 麦克风后端
- **定位**:GUI --microphone 此前挂 NoCaptureDevice(fail-closed 但永不流);本轮接入真实 eCapture 端点。
- **新增**:include/rtsc/audio/wasapi_capture.h + src/audio/wasapi_capture.cpp(整文件 #if _WIN32;Linux 存根返回 nullptr);rtsc_audio 加源;新 rtsc_wasapi_capture_tests(2 tests/12 checks)+ add_test(wasapi_capture)。
- **线程模型([MS-Learn] 契约)**:Open() 在调用线程建 COM 并启专用采集线程;GetBuffer/ReleaseBuffer 全部在该线程;析构 join 后在创建线程 Release——满足"配对同线程 + Release 与 GetService 同线程"。
- **真机抓到并修复两处缺陷**:①mix_bytes_ 从未填充 → Initialize 无格式 → Open 恒失败(看似 fail-closed 实为不可用);②端点为 float/单声道时 block_align 沿用端点值(4)与 bits=16 矛盾 → 改按**输出布局**(channels*2)报告,与 AppendConverted 的 int16 转换一致。
- **接口**:OpenWasapiCaptureDevice()(自由函数,防与静态成员 Create 同名);Read(pcm, max_bytes) 由调用方给预算;format() 返回 SndinAudioFormat。
- **变异**:M17a 去 mix blob 保存→Open/ok 红;M17b 用端点 block_align→格式断言红;均恢复绿(2/12/0)。
- **GUI**:main.cpp 用 WasapiDevice 桥接(Supports 仅应答协商格式、Open/Close/Read 转发),Win32 用真设备、非 Win32 用 NoCaptureDevice;InstallAudioInput(capture, ...)。
- **验证**:C0 Release+Debug 零警;wasapi_capture 2/12/0(真机有端点);audio_source 4/32/0;client 57/330/0;mstsc_args 23/153/0;全量 ctest **111/111 passed 106.03s**。
- **过程陷阱**:①Windows.h 的 min/max 宏会改写 std::min(C2589/C2737)——须 #define NOMINMAX(本文件局部,用后 undef);②本地类内 static constexpr 数据成员非法(C2246)→ 改 enum : size_t;③基类私有构造使派生类构造被删(C2280 连锁假错)→ protected;④PowerShell 字符串替换含 \n 时被当字面量,污染注释。
- **未验证**:真实 Windows RDPEAI 服务端对端下的端到端音频(需宿主发起 AUDIO_INPUT);多端点选择(仅默认端点)。
## 批806(2026-11-25):摄像头重定向(UVC 识别 + USB 门禁 + --camera)
- **定位**:RDP 摄像头入会话的标准路径是 USB 设备重定向(RDPDR/URBDRC);本轮让客户端能识别并共享摄像头。
- **新增**:include/rtsc/usb/usb_device.h:IsCameraDevice()(device_class==0x0E,或 hardware_ids/compatibility_ids 含 Class_0E)+ UsbDeviceInfo.device_class 语义注释;src/usb/usb_win32.cpp:ReadDeviceInfo 打开设备读首个接口 bInterfaceClass 填 device_class(失败留 0,回退 id 串)。
- **GUI**:main.cpp --camera[=true|false](默认 false,usage 行);camera_only = camera_switch && usb_spec==nullptr;门禁 UsbGateEnabled(usb_spec) || camera_switch;设备过滤改用 IsCameraDevice(camera_only) 否则 UsbSpecAllows。
- **红证与假测试纠正**:首版用例仅查 device_class 与 compatibility_ids,M18a(去 hardware_ids 扫描)仍绿=假测试;补 hw_only(仅 hardware_ids 带 Class_0E)后 M18a 转红(uvc/hw_only 两断言)。M18b(去 device_class 判定)→desc_only 红。均恢复绿(132 tests/714 checks/0 failing)。
- **变异 M18a/M18b**:红→恢复绿;C0 Release+Debug 零警;rdpusb 132/714/0;client 57/330/0;wasapi_capture 2/12/0;mstsc_args 23/153/0;全量 ctest **111/111 passed 101.39s**。GUI 冒烟:--camera=maybe 拒绝(exit 2)、--help 含新行。
- **过程陷阱**:①UsbDeviceInfo.hardware_ids 是 vector<string> 非 u16string(u8"" 前缀不适用);②OpenDeviceHandle 定义在 ReadDeviceInfo 之后→需前向声明;③PowerShell 替换含 \n/多行块易不命中,改用行号精确删除验证。
- **未验证**:真实 UVC 摄像头真机枚举与共享(需物理摄像头);真实 Windows 服务端对端;连接对话框未接入 --camera。
## 批807(2026-11-25):连接对话框接入麦克风/摄像头 + 两处真实缺陷修复
- **缺陷1**:--camera 只打开了通道门禁,枚举器创建仍按 UsbGateEnabled(usb_spec)(main.cpp:2503),无白名单时枚举器从不创建→一个摄像头都共享不了。修:UsbGateEnabled(usb_spec) || camera_switch。
- **缺陷2**:ConnectionRequestToArgs(mstsc_args.cpp:194)丢弃 microphone/camera→对话框确认的连接静默丢失两个重定向。修:三态码 1/2 分别发 --microphone=true/--no-microphone、--camera=true/--no-camera。
- **契约扩展**:BuildStaticChannelNames/NeedsDynamicChannelTransport 新增 camera_redirect 末位参数;ConnectionRequest/DialogDraft 新增 int microphone=0; int camera=0;DialogModel SetField/Field/Seed/DialogDraftToRequest 全链路。
- **Win32 控件**:kIdMicrophone/kIdCamera、kMicrophoneBox{24,394,190,22}/kCameraBox{224,394,166,22}、kClientHeight 520→556、错误条 400→426、kConnectBox 432→452;debug channel 增 microphone/camera 字段;ApplyField/DrawControl/WM_COMMAND/UpdateTabVisibility/CollectFromControls 全部接入。
- **测试**:test_mstsc_args +2 用例(25 tests/163 checks);test_connection_dialog +1 结构守卫(21 tests/130 checks)。
- **变异 M19a**(camera 判定失效)→drdynvc 断言红;M19b(丢 camera 分支)→--no-camera/--camera=true 红;均恢复绿。C0 Release+Debug 零警;全量 ctest **111/111 passed 97.51s**。
- **陷阱**:M19a 首版删掉形参触发 C2220(warning-as-error)而非测试失败——变异必须保持形参被使用;改用 (camera_redirect && false) 命中。
## 批808(2026-11-25):RDPEAI 采集落盘(WAV 录音)+ --record-microphone
- **新增**:include/rtsc/audio/wav_recorder.h + src/audio/wav_recorder.cpp(平台中立,RIFF/WAVE 44B 头、每次写后回写 RIFF/data 长度、非整帧拒绝、空块 no-op);CMake rtsc_wav_recorder 静态库 + rtsc_wav_recorder_tests + add_test(wav_recorder),rtsc_urbrdc 与 rtsc_gui 链接它。
- **接入**:RdpeiClient::set_recorder/recording_path;MSG_SNDIN_OPEN 成功时由 handler 用**协商格式**开文件(Close 旧文件→按 chosen 的 channels/rate/bits 打开),Poll 内写入的字节与服务端收到的完全一致;main.cpp --record-microphone + usage。
- **测试**:test_wav_recorder.cpp 4/42/0;test_rdpei_client.cpp +1 用例(12/95/0)。变异 M20a(去 recorder_ 写入)→data_bytes 0 红;M20b(Riff 长度不随数据增长)→两处 Le32 断言红;恢复绿。C0 双配置零警;全量 ctest **112/112 passed 91.35s**。
- **本批修复的真实缺陷**:①文件名被截断——snprintf 把 ".wav" 算进 32 字节缓冲,输出 ...09.;改用 TwoDigits 拼接。②**第二次 Write 覆盖第一块**——RewriteSizes 回写头部后文件指针停在 44,下一次 append 落在错误位置(52 字节而非 60);新增 Append() 先 fseek(END) 再写。③测试中在作用域内读文件触发析构二次 Close 的 SEH 崩溃,改为显式 Close 后再读。
- **陷阱**:①MSVC fopen C4996(warning-as-error),统一走 fopen_s 包装;②测试对 u16 字段误用 Le32 读取导致假失败;③默认构造函数缺失(C2512);④rtsc_urbrdc 未链 wav_recorder→LNK2019,需 PUBLIC 链接。
- **未验证**:真实麦克风+真实服务端 RDPEAI 端到端出 WAV;录音时长/采样率以真机为准。
## 批790 复验(2026-11-25):orders 精确脏区 + 静态库增量构建陷阱
- **落地**:OrderEngineResult.has_dirty/dirty(order_engine.h:88-100);AccumulateDirty 裁剪并集(order_engine.cpp:51-68);graphics fast:507-514 / slow:591-600 用 has_dirty→MarkSurfaceRectDirty,无矩形时 coarse 兜底;RenderTo(dst,dirty) 已按 dirty 映射裁剪(graphics.cpp:2252-2304)。
- **主代理独立复验**:orders 150/6108/0、graphics 156/1518/0;变异(忽略 left/top)orders 4 failing/7 checks、graphics 2 failing/3 checks;C0 Release+Debug 零警;全量 ctest Release 112/112 passed 106.84s。
- **陷阱(重要)**:cmake --build --target <exe> 在依赖为静态库时不重编该库,源码已恢复仍显示旧红;必须 --clean-first 或全量构建后再判绿。另:变异时勿制造 C4100 未引用参数(会被 /WX 变成编译失败=无效红)。
- **调度事实**:idle 子代理 delete 被门拒(非调度者禁破坏性动作),已如实登记不伪称完成。
## 批808 收尾(2026-11-25):WAV recorder discover 条目清算
- discover.md:606-612 三条笔记现状:[READ:src/audio/wav_recorder.cpp:33-41] snprintf+char buf[32] 结果被丢弃 -> C12 无效代码,已删除(TwoDigits 逐段拼接,line 37-40)。[READ:122-125] fopen 已 fopen_s 双平台(C4996 消除)。[READ:151-164] Write->Append(SEEK_END)->RewriteSizes(每帧回写尺寸),顺序正确,无需改。
- 产品代码净改动:src/audio/wav_recorder.cpp 移除 snprintf/buf[32](净减,无新增)。测试文件无改动(变异作用于已有 round-trip 测试)。
- 变异反证 M21(PatchSizes 不回写 RIFF/data size):[BASH] wav_recorder_tests 4/42,2 failing/4 checks,exit=1;恢复 GREEN(hash 210094AA692B...E6B66,与 .opencode/backups/wav_recorder.cpp.GREEN 一致)后 4/42/0,rtsc_rdpei_client_tests 12/95/0。有效红成立。
- C0:全量 Release + Debug BUILD_EXIT=0 errors=0 warnings=0;ctest Release **112/112 passed 104.40s**。

## 批810(2026-11-26):缺凭据对话框资源三态被静默丢弃

- **缺陷形态**:同一对话框有两条入口路径(无目标重入 main / 缺凭据回填主变量),无目标路径经 ConnectionRequestToArgs 完整携带资源三态,缺凭据路径手工回填时只恢复 host/port/domain/user/password/tls,**丢 clipboard/audio/microphone/camera**。对话框勾选的资源开关到达 MakeDriver 前消失。
- **判据(多渠道对话框结果的一致性)**:凡"对话框结果 → 连接配置"有多条翻译路径,必须逐条核对每字段;重入式(转 args 重新解析)与回填式(直接合并变量)不能想当然等价。
- **判据(可测纯函数)**:把"三态→布尔覆盖"抽成 ApplyDialogToggle(int,bool)(0=保留,1=/2=双向),GUI main.cpp 消费,测试锁定语义——比结构守卫强(结构守卫只证"有调用",纯函数证"语义对")。
- **排坑**:main.cpp 是 CRLF!结构守卫测试用 '\n' 跨行匹配会 4 FAIL。同仓新文件(LF)与历史文件(CRLF)混存,读源断言默认按单行 token 匹配,跨行匹配前必须先确认行尾。
- **变异记录**:MUT1/2 删 ApplyDialogToggle 单分支 -> 单向断言红;MUT3 删 main.cpp 合并行 -> 结构守卫红;均恢复 GREEN。

## 批811(2026-11-26):无目标重入路径 --xxx= toggle 记住拆槽 → 位置参数错位

- **缺陷形态**:无目标启动 → 对话框确认 → 重入 main。`recognised_options` 对带 `=` 的 toggle(`--clipboard=true`)记住裸名+值两槽,重入第二遍解析时裸 `--clipboard` 不匹配任何 option 分支 → 落 `args.emplace_back` 位置参数,挤占 width/height 槽,ParseDimensionArg 报"非法宽度" return 2。分离式选项(`--bpp 32`)用 `argv[++i]` 能正常重建,仅带 `=` 式损坏——**同一选项两种拼写行为不对称**。
- **判据(重入/重放选项必须保留完整拼写)**:凡"把命令行选项记住并在后续重入中重新解析"的机制,记住的必须是与原解析匹配的**完整 token**。解析器拆层(名字 + 值)只对"下一参数即值"形式的选项成立;带 `=` 的形式必须整体记住。
- **判据(行尾混存)**:main.cpp 历史 CRLF 与后来编辑的 LF 段混存(camera 分支是 LF)。做多行锚点替换前必须先探测目标段行尾;用 `E='\r\n'` 构建的 anchor 不匹配 LF 段。
- **变异记录**:MUT(camera 分支回退拆槽)→ 结构守卫红;恢复 GREEN。红证首次 4 FAIL(camera 拆槽 + `--no-*` 也残留裸名计数),修复后 26/165/0,变异 1 红证明守卫有效。

## 批812(2026-11-26):debug 通道 JSON 往返缺陷——手写解析器必须处理转义

- **缺陷形态**:connect_dialog_win32 的手写 `ExtractString` 找下一个裸 `"` 即结束,不处理 `\"`/`\\`/`\uXXXX`。`JsonEscape` 输出转义形式,但读回侧不 unescape → debug 通道 `dialog_set_field` 无法设含引号/反斜杠的值、把 `a\"b` 截成 `a\`。
- **判据(JSON 往返对称)**:任何"手写 JSON 解析"若配对侧(`JsonEscape`)产转义形式,读回侧必须**按 JSON 规则 unescape**——找值结束引号时必须跳过 `\"`(转义引号不是结束符),并解码 `\\`/`\n`/`\uXXXX`。只 escape 不 unescape = 单向通道。
- **修复形态**:抽 `JsonExtractString(body,name)` 纯函数(key 词边界 + 完整 unescape + 未闭合返回空——与旧语义一致),Win32 侧委托。可测 + 无窗口依赖。
- **变异记录**:MUT(`if (c=='\\' && false)` 使转义分支不可达)→ 3 断言红(含转义的值全挂);恢复 GREEN 27/170/0。注意 `&& false` 在 /WX 下**不触发** C4127(非常量折叠?实测通过编译)——这是个可用的不可达变异形态。
- **排坑**:Copy-Item 恢复 GREEN 后必须 touch 源时间戳否则 MSBuild 跳过重编(再次命中,记忆重复强调);PowerShell 内联 python 含双反斜杠必炸,独立脚本。

## 批813(2026-11-26):批812 引入的回归——解析器不容忍 JSON 空白

- **缺陷(真机实证)**:`JsonExtractString` 的 key 边界检查只接受前驱 `{`/`,`;pretty-print 的 `, "button"` 前驱是空格 -> 返回空 -> debug 通道 `dialog_click` 报 `unknown button`。紧凑形式正常,带空格全挂——**上轮修复(批812)引入的回归**,单测只覆盖紧凑形式所以没抓住。
- **判据(手写 JSON 解析器)**:JSON 允许任意空白,解析器必须在每个语法边界容忍空白(key 前、冒号前、值前)。单测必须**同时覆盖紧凑与 pretty-print 两种形态**;只测自己构造的紧凑串 = 假覆盖。
- **判据(修复即引入回归的机制)**:新写解析器时,原有调用方可能一直发带空格 body(本次 debug 客户端就 pretty-print),而新单测只按作者习惯构造紧凑串。验收必须在**真实调用方的实际输入形态**上验证(本轮真机 POST pretty-print 才发现)。
- **真机验证法(可复用)**:`rtsc_gui --ui-debug-port=N` + Python urllib POST(避免 PowerShell/curl body 破坏) + `dialog_state` 回读,是 GUI 模态对话框的唯一可自动化验证通道。
## 批814(2026-11-26):GUI 四缺陷修复 —— 全屏无出口/折叠按钮/DPI 丢态/父窗口

- **全功能缺陷模式**:「全屏移除菜单,但菜单是唯一出口」是 GUI 常见陷阱——任何"进入某种移除控件的状态"都必须枚举该状态下的全部出口(快捷键/系统菜单/悬停条),否则=玩家进入无出口房间。本修复加 restore 按钮 + ESC 双出口。
- **交互桌面测试的可靠性边界**:`PostMessageW` + `PollEvent` 的 WM_DPICHANGED 处理跨多个 PollEvent 调用有消息时序不确定性,无法稳定红证。**交互测试不稳时必须改用结构守卫**(读源码断言)以获得确定性红绿。判据:测试的稳定性优先于"交互真实性"。
- **CRLF 教训再命中**:window_win32.cpp 是 CRLF(1737 CRLF + 1 LF 混存),所有多行替换必须先 `.replace('\r\n','\n')`,写回时 `.replace('\n','\r\n')` 再 write(newline='')。十行以上的多行锚点坚决走独立 .py 脚本,断言 count==1。
- **`if (false)` 变异陷阱**:在 /WX 下 `if(false)` 触发 C4127→C2220 编译失败=无效变异。**替代**:删除关键语句但保留变量引用(如 `if(was_fullscreen){ }` 空块),既保持编译通过又改变被测行为。
- **连接信息对话框折叠**:任何"折叠/展开"布局都必须在每次状态切换时重排所有受影响的控件,常量布局(固定 y)会因高度变化飞出客户区。折叠高度必须容纳"保留区+按钮行"。
## 批815(2026-11-26):/multimon 菜单状态广播

- **会话级 vs 窗口级状态**:WinKey 路由、全屏、智能卡、zoom/fit 的 menu_state 是"会话级 UI 状态",每个窗口的菜单都显示它;在 /multimon 存在多窗口时必须广播到所有窗口,否则 per-window 更新会让其他窗口菜单/转发门陈旧。**判据**:任何共享同一个 menu_state 的 UI 状态,其每次更新都必须遍历所有窗口;单窗口模式是广播的特例,不特殊对待。
- **结构守卫能量**:跨 main.cpp(不可链接进测试)的"每处窗口状态更新"语义,用"禁 per-window 写 + 要求 for 广播"的守卫可稳定红绿;且守卫能暴露截图式盲区(首版守卫抓到 :2179/:3679 两处漏网)。**守卫比人工 grep 更彻底**——它把"必须广播"变成可执行断言。
- **上下文锚定**:多行 anchor 若在源码多处出现(`if (!windows.empty()) windows[0]->SetViewMenuState`),必须带上文唯一化,否则 assert count=N 直接抛错——是保护而非阻碍。
## 批816(2026-11-26):debug 通道静默截断 + 对话框字段值语义分裂

- **debug 工具静默截断 = 真实缺陷**:任何把 int→uint8_t/int16 的注入通道都必须做范围校验;截断会让操作员看到 ok:true 但注入的是错误键/钮/坐标。"所见即所得"的输入工具其边界必须显式拒绝,不能静默损坏。**判据校验**:8-bit 字段(0..255)、按钮(1..5)、int16 delta(±32767)都要写死边界,且与同文件其他已校验字段风格一致。
- **值语义分裂**:同一字段在两个层(tls 复选框 vs 模型 SetField)接受不同的值集("true" vs "true"|"1")必然造成"命令生效但 UI 不反映"或"UI 回写覆盖命令"。**判据**:对话框每字段的值契约必须在模型层唯一确定,win32 控件必须与模型同集;修复时以"资源类分支"为模板统一。
- **自查修正**:初审想给坐标加 uint16 校验,发现 desktop 边界校验已覆盖(坐标 < desktop_width 必然 < 65535)后回退——**避免添加不可达的防御**,宁可只修真实缺口。判据:防御只有在可达时才有价值;与既有守卫重叠的校验是死代码。
- **文本注入通道范式延续**:ParseInputEvents 全部数值字段(scancode/button/x/y/dx/dy/wheel/code)的边界都应接受审计——本轮补齐 scancode/button,坐标已由 desktop 校验覆盖。
## 批816c(2026-11-27):owner-draw 复选框 BM_* 失效 = UI 控件状态根本缺陷

- **BS_OWNERDRAW 按钮的 check state 由 owner 管理**:自绘按钮(对话框用 CreateButton + BS_OWNERDRAW 做暗色复选框)不响应 BM_SETCHECK/BM_GETCHECK 来管理工作状态——绘制完全走 WM_DRAWITEM 的 owner 代码。**任何对 owner-draw 复选的 BM_* 读写都是死代码**;状态必须存对话框成员(本修复用 checked_[id] 数组)。
- **判据(UI 状态权威)**:自定义绘制控件的「逻辑状态」必须与「绘制输入」同源。若绘制读 A(成员),写入却走 B(BM_*),必然出现"写了没反映"或"画了没存"。**凡是 owner-draw 控件,状态机必须全部绕开控件内建消息,统一走 owner 持有的一份状态**。
- **实机 debug 通道是缺陷探测器**:批816 结构守卫只证明源码形状,但实机 `dialog_set_field` 暴露了"控件状态没反映"——结构守卫够不到运行时行为。**验证 GUI 状态一致性必须实机跑 debug 通道**(改值→读 state→断言),这比任何结构守卫都接近真相。
- **对话框 initial 预填充必须覆盖全部 CLI 开关**:无目标路径构造 ConnectionRequest initial 时漏任一 CLI 解析出的开关(如 --tls-insecure) = 该开关被静默丢弃。判据:**双入口**(无目标/缺凭据)的 initial 填充必须逐字段对齐,共用同一字段清单。
- **诊断救火法**:遇到"某 UI 状态不反映",在写入点加 fprintf 看参数与句柄有效→再在写入后立即读回验证消息是否生效——一次定位是"参数错"还是"通道失效"。本次两探针(参数打印 + 写后读回)锁定 BM_* 完全无效。
## 批817(2026-11-27):会话级 UI 状态重置代价 + 稳定性 ID 不随轮询再生

- **窗口对象持有会话级 UI 状态**:Win-key 路由/标题/全屏/View 菜单勾选都活在 Window 对象上。任何重建窗口的路径(DPI 改变、/multimon 由单窗口切多窗口、后端重建)都必须**主动重放**这些状态,否则新窗口落到后端默认值——静态写 windows[0] 的初始化代码不会自动重放。
- **区分"窗口转发"与"CDP注入"的输入**:input_sends 把窗口事件和 debug 注入混在 pending_input 队列一起计;而 input_forwarded 只统计窗口自产事件。**两个指标语义不同必须分开计数**——快照字段从声明到填充要完整(声明了没人在 main 填 = 恒 0 假读数)。
- **稳定性 ID(活动 ID)不应随轮询再生**:凡是"会话级稳定标识(activity_id/session_id/timestamp 指的是连接时刻)",每次采集调用重新随机生成就是缺陷;client 构造时已生成 activity_id_,collect 应传覆盖,CollectSessionInfo 保留默认生成给无会话上下文(测试)用。**纯函数的默认随机 + 调用方覆盖 = 两全**。
- **结构守卫锚必须与代码结构匹配**:守卫用 find("X", offset) 找"X 在某位置之后"时,若 X 的位置实际在 offset 前(变量在销毁前声明),断言必假红。守卫应先读真实代码确认目标语句相对锚的顺序。
- **pin 类按钮点击改变状态必须主动重绘**:自绘控件(local bar 绘制)在点击改状态后必须 InvalidateBar/InvalidateRect,不能等帧循环或鼠标移动;静默会话没有渲染循环,不主动重绘就是"点了没反应"。
## 批818(2026-11-27):裸指针借用者必须与借用物同生命周期;坐标空间是渲染缺 Debug 之源

- **裸指针借用的生命周期必须对齐**:set_recorder(recorder.get()) 把裸指针借给会话期对象(RdpeiClient),recorder 却声明在局部 setup 块 → 块退出即 UAF。判据:**凡是 `x.get()` 借给长生命周期对象的,借用物必须与借用方同生命周期或更高**(unique_ptr 升到借用方作用域/成员),否则就是悬垂指针等待触发。这类缺陷在 --microphone(条件开)==双语:本地路径不崩(recorder 未 set),远端路径必崩/静默。
- **渲染的 `dirty` 矩形必须用源坐标系**:RenderTo/RenderMonitorTo 读 dirty 为**源(RDP 桌面/union)坐标**;view_dirty 全量重绘若误用窗口/单显示器目标尺寸,会漏画远侧区域(多窗口 union 尾段/缩放边缘)。判据:**渲染入口的"坐标空间"必须先确认**(源 vs 目标),全量矩 = 源尺寸,不用视口。
- **重连重置清单按通道枚举必须完整**:每加一条会话通道(URBDRC/RDPEAI/DVC),重连块都要 Reset 它——漏一条 = 该通道重连后永久失效(陈旧 channel_id 不匹配新会话)。判据:**"重连重置所有会话通道"是循环不变量,新增通道时 checklist 必须同步**。
- **本地可测的缺陷若只出现在特定组合双开时**:--microphone(仅开麦克风)不崩,--microphone+--record-microphone 双开才触发,说明默认测试路径未覆盖组合——**审计/测试覆盖要包含特征组合开关**。
## 批819(2026-11-27):阻塞等待必须可中断以响应边界条件

- **循环/等待里的阻塞 sleep 会挡住边界检查**:重连退避的单次 sleep_for(delay_ms) 期间,`all_closed()`/用户关闭事件永远不能执行——消息泵冻结,窗口关了还继续重建 transport。判据:**长等待一律拆小片 + 每片重查退出条件**(250ms 步 + if(exit)break),并在恢复动作前再验一次。
- **守卫字面必须与实现完全一致**:守卫断言 for 循环头时,漏写增量子句(waited)导致假红——守卫先按源码精确读再断言,禁止凭记忆写。这本身不算缺陷证据,但会浪费一轮。教训:守卫里引用代码行,先 [READ] 再写字符串。
## 批820(2026-11-28):字节索引/前缀匹配是解析器两大坑 + 实机 save-rdp 是解析级验证

- **toggle 的 '=' 位置索引必须与字符串长度同源**:`--clipboard=` 前缀 12 字符但 with_value 用了 a[9](正确是 a[11])——复制粘贴其它 toggle 时索引漏偏移,导致 `--clipboard=true` 永远当 false。判据:**写 `strncmp(a,"--xxx=",N)` 时 '=' 就在 N-1 位,`with_value` 必须用 a[N-1],不得手写其它索引**;此类每个 toggle 都要核对索引。
- **strncmp 前缀匹配无法区分"选项+尾巴"与"选项"**:`strncmp(a,"--camera",8)==0` 匹配 --camerafoo;a==N 位非 '=' 就静默按裸正开关处理。判据:**长选项匹配用精确/带=双分支**(`strncmp(a,"--x=",N)==0 || strcmp(a,"--x")==0`),否则任何拼错的参数被静默接受。
- **解析循环必需 catch-all**:兜底 emplace 位置槽会静默接收未知 --xxx 并把 host/port 顶错。应像 /slash 选项一样 catch-all 拒绝。判据:未识别 -- 长选项 = 错误,不是位置参数。
- **`--save-rdp`(无网络)是 CLI 解析/传递的廉价实机验证**:它能端到端反映 CLI→连接参数→文件序列化的结果(redirectclipboard/audiomode),锁屏下不需真机会话即可验证解析语义。新增解析参数后应加 save-rdp 探针。
- **再次命中**:edit/写入后 mtime 不保证 MSBuild 重编 → 实机验证前必须强制 touch 源文件。P0 首测 :0 误判"未修好",touch 后 :1。
## 批821(2026-11-28):atol = 静默吞错的解析器漏洞;usage 必须反映真实解析器

- **std::atol/atoi 把"abc"变 0、"10x"变 10**,静默接受垃圾输入——0 常被解读为"未指定/无限",尾部垃圾被忽略。判据:**任何 CLI 数值参数必须逐字符全量校验**(与 ParseBpp/ParsePort/ParseDimensionArg 同风格),禁止 atol/atoi/sscanf。本轮修 --frames/--seconds,其他已如此。
- **usage() 是解析器的文档这个命令**:新增/遗漏参数时,usage 必须同步——否则用户能解析但帮助里看不到,或帮助描述了不存在的行为(--redirect-com 错抄 "and exit without connecting")。判据:usage 与解析循环形成契约,任何参数变更两侧同改;守卫应互查两侧。
- **沿用**:实机 CLI 验证必须强制 touch mtime(老 exe 假阴性已 3 次打击)。
## 批822(2026-11-28):渲染=两段操作,坐标系各管一段

- **RenderTo(RenderTo内部源→目标映射)+ PresentRect(目标坐标)"两段坐标系"**:RenderTo 收源坐标 dirty 内部映射,但返回值是"画了多少"必须用**目标坐标**;GUI 呈现(PresentRect)是同坐标系,必须用 RenderTo 的输出而**不是用户传入的源 dirty**。判据:**"渲染函数声明入参坐标系,出参必须显式声明并验证"**——有出参数(如 present_out)而不返回实际绘制范围,调用方就会用错误坐标系复用(批818 修入不修出)。
- **变异必须可编译 + 保留参数引用**:删函数尾填充块 → C4100 未用参数被 /WX 当错误(无效变异)。判据:变异体改实现行为但保可编译;未引用参数要 (void) 或改用错误值(本用例 fill dirty 复现 G1 bug = 有效红)。
- **坐标系不仅是渲染内部**:位图(-origin)、订单(不减 origin)、RDPGFX 离屏(应 surface-local)三者要一致;多显示器负 origin 时不一致即错位。G2/G3 待考据。
## 批822(2026-11-28):坐标系 — RDPGFX 全 surface-local,offscreen 是独立 buffer

- **[MS-RDPEGFX] 每个 PDU 坐标都 relative to target surface 原点**:offscreen surface 是独立 buffer(local (0,0)=自己的左上),**写它不需减虚拟桌面 origin**;只有主面(id0,GOB buffer)才减。代码内自证:SurfaceToSurface/CacheToSurface 的 dest_pts 零 origin 平移(与位图/pointer 主面减 origin 并存)—**同一 surface 语义,函数间必须一致,不一致即 bug**。
- **变异体未用参数会 /WX=C2220**:内联 helper 变异去掉 target 引用必须 (void)target,否则变异无效(交不到测试)。
- **RDPGFX_COLOR32 线序是 BGRA**(b,g,r,xa 字段序),断言错撞反测试表现的"got r=255"不见得是 bug,先读 wire 结构再断言。
## 批822(2026-11-28):orders 主面坐标 primary-monitor-relative,需要 origin——通用组件用默认参数

- **orders 坐标 = primary-monitor-relative(同 bitmap destLeft),负 origin 多显示器要减 origin**:order_engine 作为通用渲染组件默认零 origin,graphics 通过 `SetSurfaceOrigin` 注入;orders_apply 自由函数用默认参数(origin=0)保持数百现有测试零 origin 语义不变——**"通用组件坐标 + 主叫方注入偏移"模式**(同 RDPGFX TargetOriginX/Y 主面/离屏分野)。
- **ScrBlt 源坐标也用 primary-relative**:src_origin = n_x_src - origin_x;源/目的同一坐标系都要平移。
- **brush org_x Mod8 平移不变**(100≡0 mod 8),pattern 对齐无需改 org——**Mod8 周期窗口内平移可忽略**,不能当通用解。
- **脚本顺序依赖易自毁**:多个 patch 脚本各改文件不同片段,后跑者依赖前跑者输出 → assert 失败要检查前置脚本是否已执行,不要盲跑第二个。
## 批823(2026-11-28):GUI 会话生命周期失败路径

- **"失败路径一旦建了 transport,后续 Pump 返回 true 就永远空转"**:重建 transport 后 Reconnect 失败不能 continue——transport 是已建立(connect 成功)但握手失败的 socket,Pump 对静默对端返回 true(视为正常空闲[client.cpp:425-432]),回循环顶永远不再进重连分支 → 僵尸会话。**失败分支必须 break 或显式退出,不能 continue 进"正常"循环**。
- **Console 子系统的 GUI 不能依赖 printf 反馈**:双击启动用户看不到 console;失败必须 MessageBoxW/对话框。u16string 临时对象悬垂:`.c_str()` 前必须持有 const std::u16string。
- **WM_CLOSE 由 DefWindowProc 销毁窗口后必须同步清成员 hwnd_**:否则析构 Destroy() 对死句柄再 RemoveClipboardFormatListener/DestroyWindow(use-after-destroy)。WndProc 用局部 hwnd 参数,置空成员安全。
- **变异脚本必须用 CRLF 匹配 + 变异前确认备份**:文件 CRLF 时 python 脚本 old 串用 LF 找不到;备份 Copy-Item 失败=无恢复锚点(手工 edit 恢复)。
## 批823b(2026-11-28):GUI 渲染/事件循环 + 断开语义

- **主循环必须跳过 closed 窗口**:windows 向量不含删除(多屏下关一窗仍留 closed_=true 元素),渲染与事件轮询若不跳过 closed 窗口,每帧仍对死句柄合成/上传(性能空转 + 潜在 dead-HWND 操作)。**窗口关闭 ≠ 从向量移除**。
- **"断开"是会话语义不是窗口语义**:多屏下点任一窗口的"断开"必须关全部监控窗口;窗口层不能越权(只知道自己),用 kUiCommand 上抛给前端广播。
- **main.cpp 部分行是 LF(非 CRLF)**:kCmdDisconnect 块 `}` 后是 LF——变异/守卫脚本字符串匹配要读实际字节(io.open newline='' 保留 CRLF,但文件中 LF 行仍 LF),禁止假设全 CRLF。
## 批824(2026-11-28):剪贴板/通道审计

- **一次性守卫状态是"会话级一次",不随协议再触发的事件变**:`file_list_requested=true` 后,即使 cliprdr 收到新 Format List(内容变了),门仍关 → 第二次复制操作失效。**状态门要与"事件再次到来"对齐**——把请求逻辑下沉到协议层(OnFormatList 每次 auto-request,用 pending_format_ 串行防重发),比 GUI 层的哑门健壮。
- **行为测试变异必须重编再跑**:变异源文件但跑旧 exe = 假绿(测试编译进二进制,不是读源)。变异前 touch + 重编;守卫型测试(读源文本)才免重编。
- **RTT 语义**:NoteInputSent 记录发送时刻,NoteInboundData 关闭 RTT——GUI 未接线则恒 N/A。接线点=每次 SendInput 成功路径。
- **服务端拒绝结果码(device_replies_)要暴露**:有 map 无 getter = 用户永远不知盘符被拒。
## 批825(2026-11-28):rdpdr 设备拒绝暴露

- **私有 map + 无 getter = 数据被丢弃**:device_replies_ 记录结果码但 IDNone 读取,用户永远不知盘符被服务器拒绝。**Take + clear = 一次消费**(GUI 每帧拉一次只报一次),避免重复 printf。[MS-RDPEFS] 2.2.2.1:result_code 0=OK,非 0=拒绝(可无 NTSTATUS 名仅码)。
- **[MS-RDPEFS] DR_CORE_DEVICE_ANNOUNCE_RSP 的 0/非 0 判定**:协议判定比猜测状态名可靠,输出码+dos_name 即可用户可感知。
## 批826(2026-11-28):USB 热插拔 reconcile

- **一次性门(usb_devices_added)是热插拔反模式**:只在 ready 后首帧 Enumerate,后续插入的设备永不 announce;修复 = 每帧 diff(枚举快照 ∖ 已 announce)。拔出同样要 RemoveDevice(服务器残留重定向句柄)。**枚举 sourced 变化驱动 announce/retract 的模式比"枚举一次"健壮。**
- **纯函数扩散**:diff/gate 逻辑抽 usb_reconcile(照 diag_format 模式)让热插拔判定可测;main 只做消费(AddDevice/RemoveDevice)与 printf。守卫测 main 文本(每帧 diff + RemoveDevice 调用存在 + 一次性门消失)。
- **行尾三文件**:rdp_usb_client.h=LF、rdp_usb_client.cpp=CRLF、test_rdpusb=CRLF 主体、main 新 body 若 LF 插入 CRLF 上下文会重复 #endif。**patch 前必须验目标行尾**(已多次命中)。
- **CHECK_EQ 不支持 std::string**:ids[0] == info.instance_id 必须用 CHECK(...==...)。
## 批827(2026-11-28):GUI 窗口标题三态

- **标题是最省的用户状态通道**:窗口标题已有 host:port,追加连接状态(连接中/已连接/已断开)零新 UI;默认参 kConnected 向后兼容既有调用。**凡是用户需要区分「正在做什么」的地方,优先复用既有文本通道(标题/状态行)而非新建控件**。
- **文本守卫的 CRLF 陷阱(再次强化)**:std::ifstream 文本模式把源文件 CRLF 读成 LF,守卫源码里写 `\r\n` 是 C++ 转义为真实 CRLF → 与 LF 化的内容不匹配。**守卫锚一律用 `\n`(LF)**。
- **守卫唯一性决定敏感度**:`rfind("for (auto& w : windows) {", entry)` 命中更早的同类循环 → 删目标块仍绿 = 假绿。**守卫锚必须选中目标块独有的文本序列**(2 行连续锚),且变异后必须真红验证(变异验证是守卫敏感度的唯一证据)。
## 批828(2026-11-28):无效盘符静默告知

- **请求与存在的差集必须显式化**:配置(盘符/COM/打印机 spec)请求的资源若主机没有,静默过滤=用户以为已共享。**凡枚举过滤必须有"请求-未命中"报告**(差集),不满足=吞错。
- **ALL/DYNAMIC 不构成遗漏**:ALL 只能选主机有的,DYNAMIC 语义=以后热插拔;无效 token 宁空勿宽(与 SelectDrives 同 fail-closed)。纯函数返回值设计要考虑这三种"无意见"情形。
## 批829(2026-11-28):智能卡运行期切换

- **会话级属性≠运行时不可变**:SCARD 能力/设备原先只在握手期构建,看似"必须重启",实际 [MS-RDPEFS] 2.2.3.1/2.2.3.2 允许握手后增删设备。**判"只能重启"前必须先查协议是否允许增量**。
- **没有独立单设备 announce packet**:MS-RDPEFS 的 DEVICE_ANNOUNCE 就是 DEVICE_LIST_ANNOUNCE(0x4441)带 count=1;凭空造 `kPakidCoreDeviceAnnounce` 同值常量毫无意义(已删)。**协议常量不得凭想象新增**。
- **proto parse 的入参契约不统一**:RdpdrDeviceListAnnounce/Remove::parse 吃"含 RDPDR 头的完整 PDU",RdpdrDeviceAnnounce::parse 吃 (ptr,size) 且不含头。测试喂错形态会得到"解析恒失败"的假红。
- **菜单切换必须落到协议动作**:仅 printf+重画勾选=假实现;守卫须钉 handler 区段内出现真实的 Enable/Disable 调用,并禁止旧 no-op 文案。
## 批830(2026-11-29):对话框资源开关三态贯通

- **新开关必须一次贯通五层**:draft 字段 → SetField/Field → Seed → DialogDraftToRequest → args 发射器 → win32 控件/JSON/回填/采集。少任何一层都表现为"勾了没用",且守卫只能发现漏层、行为测试才能证明值真的到达请求。
- **三态码(0 未设/1 开/2 显式关)是"用户意图覆盖默认"的唯一表达**:0 让前端默认生效,2 才压过 env/.rdp。任何新重定向开关都必须复用这套码,禁止用 bool(会把"没动"误判成"关闭")。
- **测试预期错与实现缺必须分辨**:断言失败先对照数据流分支(如 DialogDraftToRequest 只在 kPassword 页写资源字段),再决定改实现还是改测试;直接改实现去迎合一个错的预期是最坏路径。
- **纯数据结构不许假装有方法**:DialogDraft 无 SetField/BuildRequest,测试必须经 DialogModel;写测试前先读类型定义。
## 批832(2026-11-29):argv 重入与真机验证纪律

- **argv 回放只接受完整 token**:凡是选项带值(--drives=ALL),存参必须 remember_option(a) 一整条;拆成 flag + value 会在重入时把 flag 当位置参数,顶掉 width/height。守卫必须为每个带值选项同时禁止拆分形式并要求完整形式。
- **前向扫描型守卫的数组须按源码顺序**:find 从上次命中处继续,顺序错了得到 npos 假红,不是被测代码错。
- **GUI 真机验证三条铁律**:进程必须分离启动(WScript.Shell.Run / start,b),stdout 重定向到文件,交互走 --ui-debug-port 的 dialog_set_field/dialog_click;禁止前台重定向(管道被占,命令超时)与鼠标注入。
- **观感结论必须基于原图像素**:缩小截图的 bicubic 模糊会把可读浅灰(pixel max 183)看成近黑,先放大 2x 并取区域 max/avg 再判定。
## 批833(2026-11-29):源码守卫 vs 行为测试

- **源码 find 守卫无法证明行为**:把判定改成绝不成立的值后守卫仍绿,说明它只验字符串存在。凡值是否真的生效的验收,必须把逻辑抽成纯函数写行为测试;源码守卫降级为是否接线的辅助检查。
- **等价变异体不是假测试**:形如 x==1?true:(x==2?false:cur) 与原 ApplyDialogToggle 语义相同,全绿属正常。变异必须真正改变语义(反转/错位/忽略输入)。
- **W4 警告即错误会干扰变异设计**:C4100 未引用参数在 /W4 /WX 下直接失败,变异若让参数失效就不编译;变异要么保持参数被引用,要么接受编译失败不算测试通过。
- **同一份 ConnectionRequest 有两条消费路径**:no-target 重入用 ConnectionRequestToArgs;凭据补全路径逐字段搬运。新增字段必须在两条路径都接线,否则只有在特定入口才失效(难被发现)。
## 批834(2026-11-29):失败提示与守卫切片

- **同一含义只允许一套文案**:给新失败点写 "connect failed" 而既有守卫按首处 "connection failed" 切片,直接让老测试变红。新增提示前先 grep 同名守卫,确认它按哪次出现切片,复用同一句文案。
- **失败路径必须与最常用入口对齐**:Client::Connect 失败有 MessageBox(批823),更早的 CreateSessionTransport 却没有;越是高频(端口错/TCP 不可达)越要提示。排查用户看不见类缺陷时,先按失败发生顺序逐个失败点核对提示覆盖率。
- **位置参数空槽必须显式给空串**:rtsc_gui 的 5 槽是 host port domain user password,少给会让后续值前移,静默走错分支(凭据补全而非失败路径);真机验证第一件事是看日志首行确认分支。
- **进程残留会污染真机验证**:同一 exe 多实例时窗口枚举与 taskkill 结果会误导;每次验证前先确认进程数为 0。
## 批835(2026-11-29):.rdp 预填拆分与测试纪律

- **用户可见字符串进 UI 前必须按最小可读单元拆分**:full address("host:3390") 直接进主机框是偷懒;用已有纯函数 ParseMstscEndpoint 拆成 host/port 两字段后,用户改端口才会被正确读取。
- **测试对象是修复后的行为,不是"现状不可达"**:ResolveEndpoint 的显式 host 语义就是不拆 :port;断言它"必须拆"是证伪不了的测试。守卫必须钉 main 里真实调用拆分器 + 活路径(变异 `false &&` 必须变红)。
- **验证 .rdp 相关 UI 的三个坑**:读文件开关是 --rdp-file=(两字) 而非 --rdp(标准 RDP 安全);.rdp 文件必须纯 ASCII 无 BOM,否则首行 key 解析失败;PowerShell 内联 -c 多级引号会吞中文/冒号,必须写临时 .py 执行。
- **C4456 屏蔽教训**:局部变量遮蔽外层同名变量在 /W4 /WX 下直接失败;新变量先查作用域内是否已有同名。


## 批838/839 原则
- 缺少设备时弹一次性提示(门=请求意图 && 状态); printf 对桌面用户不可见
- 提示文本拼装抽纯函数放可链接测试的模块; 守卫锚定分支特征; 变异受 C4100 限制

## 批840 原则
- **USB 重定向"请求了但通道/枚举不可用"与音频/串口/打印机同型**: rdpusb 两失败分支(no drdynvc/no enumerator)置 usb_missing 标志, 纳入 MissingResourcesNote 汇总弹窗。
- **MissingResourcesNote 追加参数模式可复用**: 每新增一类"已请求但不可用"资源, 只需 ①加 bool 参数 ②对应分支置位 ③汇总调用传参 ④行为测试加断言+变异; 变异须防 C4100(删分支时 (void)参数)。


## 工具与编辑纪律（批838-843 合并沉淀）
- 多参数函数扩展统一模式：签名 + 全部调用点 + 行为测试断言齐改，一次编译一次跑通；排查失败先 grep 全库签名/调用是否一致。
- 变异注入/恢复统一走脚本并 assert 锚；禁止依赖命令内联替换（PowerShell 易被吞字），禁止多行 CRLF 锚（须显式 `\r\n`）。
- 写文件必须保证结构闭合：替换 `};` 时 new 若缺闭合会让后续 edit 锚失效；每次写文件后立即 grep 验证闭合行存在。
- 多文件结构改动分层：先改头文件（编译）再改实现，避免两处同时错难以定位。
- 按内容锚插入必须确认锚点唯一且位于目标作用域；插入到注释/字符串中的同名文本会产生语法错误或错位，插入后立即 grep 行号 + 编译。
- 结构守卫（pin 字符串存在）只验证"分支存在"，不验证赋值逻辑；对 flag 赋值做变异必须同时验证守卫是否覆盖（砍桩在 pin 之外则测试不全）。
- 布尔置位标志必须与判定来源变量同作用域，置位放入引用变量的分支内，不可插在块外。
- 三态字段 SetField 契约：off 传 "0"（非 "2"），非法值回 0；写测试前先复核字段契约，不自创合法值。
- 构建必须串行（一次一个调用）：并行两个构建会互锁 build 目录 .obj 报 C1083 Permission denied；已并发则先杀 cl/vctip。
- GUI 增量若依赖真实窗口/枚举基建且无自动化测试先例，收敛为模型层等价字段（别名单源），避免投机 UI；真机验证项记入待续。
- 状态别名（usb_devices == usb_spec）必须单一权威写者，别名仅是寻址路径，禁止重复状态。
- 远程批量/状态恢复通道（dialog_set_field）必须与控件字段同步支持新字段；无控件字段直接写入模型层（权威）而非丢弃，否则 RestoreState 丢设置。
- 禁止向非 Qt 项目写 Qt 专属宏（Q_UNUSED 等）；冗余三元用直接赋值替代。
- 缺失资源汇总文本与触发弹窗的门条件必须同源；新增类别缺失提示若只改汇总不改门，提示永不弹出。
- bash 在长会话后多次空参数/截断失败时立即换向（改用 edit/write 落盘），禁止死磕同一调用形态。



Batch941 stable principle: distinguish implementation-contract proof from live-environment proof; source probes and control mutations establish regression targets, while real GUI timing, peer channel reassignment, and physical-device failures remain unverified until exercised live.
Build principle: an isolated configure failure caused by missing platform tools such as `rc.exe` or `mt.exe` is environment evidence, not a product red test; keep source assertions in the isolated copy and report the tool-path failure separately.
Batch942 user decisions (verbatim confirmations): default view = aspect-preserving fit with black bars; sampling = area average when shrinking + bilinear when enlarging; this round must fix tearing/flicker (highest priority), deformation/scale quality, UI performance, and appearance/functional completeness.
Batch942 build principle: the LNK1104 kernel32.lib failure was vcvars absence, not a product defect; always configure/verify through vcvars64 before declaring a source error.
Batch942 render principle: a double-buffered presenter that converts only dirty rows into the back buffer and then swaps is not a correct frame pipeline unless the back buffer is first brought to the front buffer state. Verify by reasoning the frame sequence F0/F1/F2, not by inspecting a single call.
Batch942 hard constraint from the user: never reboot the host machine (母鸡). Forbidden actions include shutdown, restart, reboot, and any command that restarts the OS, regardless of build or driver problems. Work must stay within build, test, and file operations.
Verification principle: "verified" is a claim that needs its own evidence. Any step used to justify a conclusion about correctness (reading a line number, restoring a file, rerunning a probe) must be self-checked before its output is trusted; otherwise the instrument, not the product, is what failed.

Batch942 outcome (verified 2026-12-02 by an independent auditor that never designed or implemented the change): the GUI tearing was a double-buffer contract bug, not a sync problem. A back buffer that receives only the dirty rows and is then swapped into the front position is not a complete frame; every later paint can expose stale rows from an older frame. Correct rule: either write the dirty rows straight into the front buffer, or bring the back buffer to the front buffer state before publishing it.
Batch942 outcome: the user-visible deformation came from fit using two independent per-axis ratios. Aspect preservation requires one factor min(dst_w/src_w, dst_h/src_h) assigned directly to both scale_x and scale_y; recomputing the ratio from the rounded integer size reintroduces 1e-4 level error.
Batch942 outcome: a single bounding-box dirty rectangle is an amplification trap (fixtures showed up to 237x). A small set of rectangles with a merge threshold is the correct shape when the consumer must present exactly what changed.
Batch942 process lesson: an audit's own probe can be broken. The A-3 probe was not discriminating (both inject and no-inject modes returned the same value) and the R15 clamp was never mutated. Only a fresh third party re-mutating each assertion found both. Self-certification by the author of the probe is not acceptance.
Batch942 process lesson: memory files are append-only evidence. Never rewrite them with a whole-file write; anchor an edit on the last line instead. A whole-file write destroyed plan.md history this round and had to be restored from backup.

Batch942 outcome: chrome that is already DPI-scaled (strip height, button rects, margins) must scale its text with the same source value. A default-font glyph inside a scaled button is the classic "big buttons, tiny blurry labels" defect; derive the font height from the scaled geometry (button_size()*3/5) and rebuild it on WM_DPICHANGED, never per paint.
Batch942 process lesson: when inserting a helper above an existing function, anchor the edit on the whole comment plus signature. Anchoring on a prefix that the body also matches silently deleted the function body; the next read caught it, but a build-only check would have surfaced it much later.
Batch942 outcome: a loopback RDP session is reachable on the same host with rtsc_server_host --allow-any-credentials --test-pattern --no-enhanced, and the client must pass --rdp because --no-enhanced makes the server pick PROTOCOL_RDP; a client that did not request it aborts with "server selected a security protocol the client did not request".
Batch942 outcome: --once on the server consumes the only session slot, so the next client sees "peer closed or read error during connect". Persistent-server runs are the correct shape for GUI evidence.
Batch942 process lesson: a still frame cannot prove the absence of tearing, and a synthetic drag cannot prove pan when the window loses focus between the gesture and the capture. State which physical gesture each piece of visual evidence does and does not cover, in the evidence README, not only in the report.
Batch942 outcome: a D2D HwndRenderTarget presents inside EndDraw; D2D1_PRESENT_OPTIONS_IMMEDIATELY removes the wait for the display refresh and therefore produces exactly the without-vsync tearing a game shows. Use the default (NONE) unless the frame rate requirement genuinely exceeds the refresh rate, and prefer letting the DWM schedule GDI paints when tearing matters more than latency.
Batch942 process lesson: still-frame evidence cannot falsify a temporal defect. When the user reports tearing, the acceptance argument must come from the presentation contract (who waits for the refresh) plus a mutation, not from screenshots.
Batch942 process lesson: never run synthetic mouse/keyboard injection or full-desktop capture on the user's live desktop to gather product evidence. It captures their private work and steals focus. Ask first and use window-scoped or offscreen verification; a desktop screenshot is never acceptable as product evidence.
Batch942 outcome: turning on vsync (PRESENT_OPTIONS_NONE) is only half the fix; the present call site must also be once per frame. A presenter API called once per dirty region will pay the refresh wait once per region, which is worse than no vsync for latency. Separate staging (upload) from publishing (present) and give the backend an explicit end-of-frame hook.
Batch942 process lesson: a test can encode the defect. The old assertion required DrawFrame inside Present, which was the thing to remove. When inverting behaviour, grep the test suite for assertions that pin the old shape and update them in the same change, with a comment saying which bug they used to guard.
Batch942 outcome: enabling a vsync wait turns every present call site into a potential multi-refresh stall. Enumerate every path that can reach the present (dirty-region loop, WM_PAINT, overlay compositor) and make exactly one of them wait.
Batch942 process lesson: after changing a blocking cost model, grep the new wait's call sites instead of trusting the path that motivated the change. Two of three vsync defects in this batch were only visible by walking every EndDraw caller.
Batch942 process lesson: an assertion that counts direct call sites can be false-green when the callee itself performs the guarded side effect. Before pinning "called N times", read the callee body and assert it does not present on its own; the V3 fix passed while the double refresh wait was intact inside Repaint.
Batch942 outcome: separate staging from publishing at the API level (RepaintStaged vs Repaint), so a caller that composes extra layers can stage everything and present once. A convenience method that stages-and-presents is fine, but it must never be the one a multi-layer frame path calls.
Batch942 outcome: a test that writes a scratch file into a build-tree path is a latent failure, not a pass. Build trees are disposable; when the directory disappears the stream open fails silently and the round-trip asserts see an empty file. Scratch files belong in the OS temp directory via std::filesystem::temp_directory_path.
Batch942 outcome: a modal error box is a hang in an automated run. Failure reporting must have exactly one entry point that prints to the log always and shows a UI only when a human is present (gate it on the debug/automation flag), and the UI must use the application's own themed dialog rather than the system MessageBox, which ignores a dark theme and reads as a system crash.
Batch943 outcome: a window that paints its background only inside WM_PAINT still needs the real background brush registered on its class. Hiding or repositioning child controls exposes parent pixels that Windows erases synchronously, outside WM_PAINT, with the class brush; a null class brush means the system default white and a visible flash. Answers to WM_ERASEBKGND cover only the paint-driven erase, so checking that alone hides the defect.
Batch943 outcome: a multi-step layout (hide some children, move a shared one, resize the frame) must be wrapped in WM_SETREDRAW(FALSE)/(TRUE) with a single RedrawWindow afterwards. Repainting per step publishes every intermediate geometry, which is what the user perceives as a flash.
Batch943 outcome: bandwidth_mbps() divides by the span between the first and last sample in a one-second window, so a sparse or bursty arrival inflates it by orders of magnitude (measured 927-1245 Mbps against a server whose own IO write counters read zero). Measure inbound volume with a monotonic byte total, never with a windowed rate, when the question is "is the peer sending at all".
Batch943 outcome: a codec whose scratch planes are sized width*height must reuse them. A session re-sends the full desktop on a fixed cadence, so per-call allocation of four planes plus the output vector (about 25 MB at 1280x1024, once per second) dominates the idle CPU even though the decode itself is cheap. Grow-only thread_local scratch fixed it and cut idle CPU by roughly 18%.
Batch943 process lesson (repeat of a known trap): a per-frame timing accumulator divided by a per-frame counter silently multiplies the reported cost by the number of work items in the frame (four dirty regions reported 19.69 ms when the true per-call cost was 1.3 ms). Before concluding "this path is the bottleneck" from a self-reported average, check that the numerator and the denominator count the same thing.
Batch943 outcome: a per-call timing accumulator that wraps only part of a call is worse than no timing. read_ms measured 95.5% of a core inside transport.Read while pump_decode_ms measured 3%; splitting further showed select at 2-7 ms/s and recv at 963-972 ms/s. The instrument, not the product, decided which conclusion looked true at each level. Record the measurement boundary (what exactly is inside the timer) next to the number, or the number will be used to argue the wrong thing.
Batch943 outcome: a worker thread that owns a queue must block on a condition variable, never `continue` on an empty queue. A bare `continue` inside a lock re-acquires the mutex millions of times a second and pins one core for the entire process lifetime; the effect only appears once the owning subsystem starts (here: audio playback, i.e. right after the session activates), so an idle-before-connect measurement reads clean and hides the defect completely. Compare the worker against the project's other queue workers before claiming a subsystem is cheap.
Batch943 process lesson: wall-clock time inside a blocking call is not CPU time. `read_ms` accumulated 95.5% of a second inside transport.Read and I built a whole transport-layer theory on it; GetThreadTimes showed that thread spent 0-15.6 ms of CPU there, and the real consumer was an unrelated spinning thread at 99%. Whenever a self-reported duration is used to argue "this path is the CPU cost", the same measurement must also record thread CPU time, or the blocking wait will be mistaken for work.
Batch943 process lesson: a measurement taken in a state that never reached the mechanism under test is worse than no measurement. I twice concluded "0% CPU, the debug port is the guilty party" from runs where the GUI never connected at all; the connection needs CLI positional credentials (host port domain user password) because the dialog is not scriptable without the debug port. Verify the state actually reached its precondition (a connected session) before trusting the number.
Batch944 outcome: "the UI is ugly" is usually measurable. Two objective defects sat under that complaint: a control outline at 1.45:1 contrast (WCAG requires 3.0:1 for UI boundaries) and three checkbox rows using three different column origins. Both were fixed with one palette constant and one spacing table, and both are now pinned by tests that compute contrast and parse the layout constants instead of asserting a hex value. When a look-and-feel complaint arrives, convert it to contrast ratios and measured control rects first; "it looks bad" cannot be verified, "1.45:1 and 20.7/135.3/207.3 vs 20.7/154" can.
Batch944 process lesson: an LSP that reports missing includes for the entire file is not a build signal. Six consecutive edits in this batch reported phantom errors (window.h not found, MultiByteToWideChar signature) and one real regression (a deleted RoundPanel call) looked identical. Compile after every structural edit; never read an editor diagnostic as proof either way.
Batch945 outcome: a hover state is a contract, not a decoration. The fullscreen bar invalidated itself on every pointer move but the paint never asked where the pointer was, so all four buttons always looked identical and the user could not tell a live target from a glyph. Tracking the hit-tested button as state (and resetting it when the bar hides) is what makes the pointer answerable.
Batch945 process lesson: cite the accessibility clause, not the number. I first read "3:1" as "the resting control must have a 3:1 outline" and brightened the plate to #6B6B6B, which would have turned a quiet dark strip into a row of blocks. WCAG 1.4.11 governs the difference between a control and its states; the resting glyph was already 12:1. The corrected assertion compares rest against hover (4.27:1). A threshold without its clause can make a fix uglier than the defect.
Batch947 outcome: comparing two render paths by their decoded bytes is the cheapest way to close a whole class of theories. Gfx and the classic bitmap path produced 1,310,720 identical pixels (zero differing, zero max channel delta) for the same desktop, which retires "the new path distorts the image" permanently and cost one capture each. When a visual defect is reported and two code paths can produce the same frame, diff the frames before reading either path's code.
Batch947 process lesson: enumeration without a defect found is still progress only if the eliminated list is recorded. This batch spent most of its budget testing hypotheses (DISP loop, frame pacing, screenshot, reconnect resets, menu table) that all came back clean; the value is the recorded falsifications, not a code change. Say so plainly rather than inventing a change to look productive.
Batch948 outcome: tinting a Win32 popup background does not tint its text. MIM_BACKGROUND sets only the surface; the glyphs stay in COLOR_MENUTEXT, so a dark tint on a light-theme system yields black-on-dark and unreadable labels (measured 1.28:1). Either leave the popup on the system palette, or opt the process into dark control drawing first (the undocumented uxtheme SetPreferredAppMode) and then tint. Half of that pair is a regression.
Batch948 process lesson: GetWindowTheme returning non-zero does not mean the theme is active. It only reports that a theme handle was set; OpenThemeData(hwnd, name) returning null while OpenThemeData(hwnd, name + "::Menu") resolves is the real signal that the name parses but the rendering path is not enabled. When validating a theming change on a live process, ask the theme engine for the part you care about, not for the handle.
Batch948 process lesson (false-green twice): a structural test that greps source text will match the explanatory comment that describes the thing it forbids. My first guard searched for "SetPreferredAppMode" and my own comment contained that word, so the guard disabled itself and stayed green under mutation. Scan code lines and skip anything after // on the same line; then re-run the mutation and require red.
Batch949 outcome: a window class's background brush must outlive every window of that class, and since a class is registered once and essentially never unregistered, "every window" means the process. An instance-owned brush deleted in the dialog destructor leaves the registered class pointing at a freed GDI object; the second dialog opened then erases with a dangling handle. Use a function-local static for any brush handed to WNDCLASS/WNDCLASSEX.
Batch949 outcome: "the app looks inconsistent" decomposes into per-widget facts. Four dialogs, two of which registered the system face colour and skipped the dark DWM caption, is a measurable inconsistency once you compare the four sources; it is not a matter of taste. Enumerate every window-creating file and check the same three properties (surface colour, caption attribute, child text colour) across all of them.
Batch949 process lesson: a structural test that looks for a call must count occurrences, not test presence. My first version grepped for DwmSetWindowAttribute and stayed green with the call deleted, because the symbol also appears in the helper's own body. Require definition plus call site (count >= 2) and confirm with a delete-the-call mutation.
Batch949 process lesson: I shipped a use-after-free-shaped defect inside the very batch that was meant to fix visual consistency, and only caught it by reviewing my own diff against the existing dialogs. Reviewing the new code against the neighbouring implementations (not just against the test) is what surfaced it; the tests I wrote were satisfied by the broken version.
Batch950 outcome: a memory file written by more than one tool is only as safe as its weakest encoder. PowerShell 5.1 Out-File/Add-Content writes the system ANSI codepage into a UTF-8 file; the damage is invisible at write time and becomes permanent after the next round's full-file rewrite. Restrict memory appends to an explicit UTF-8 writer and pin it with a test that fails on any U+FFFD, or the whole point of keeping memory is lost silently.
Batch950 outcome: irreversible damage to an evidence file must be quarantined, not reconstructed. 669 lines had lost their Chinese half while their paths, identifiers and numbers survived; rewriting plausible Chinese would have manufactured evidence. Move the damaged lines to an archive with a note saying only the ASCII part is valid, and say so in the report.
Batch950 process lesson (false green, third time in three batches): I wrote the guard as for (char c : text) and used &c - text.data() as an index. A range-for reference is not guaranteed to point into the original array, so the body never inspected the bytes it claimed to and an injected U+FFFD left the test green. Iterate by index before claiming a byte scan works, and run the mutation before trusting any green.
Batch950 process lesson: a long inline PowerShell command is not a reliable instrument. Three attempts in this round died on quoting: $ expansion inside double quotes, -replace returning an array instead of a string, and Resolve-Path called on a file that did not exist yet. Write the script to a file with the editor and run it with -File; inline multi-statement PowerShell is where evidence gets fabricated by accident.
Batch951 outcome: a composer that records a size and a painter that ignores it is a stretch bug waiting to ship. Compose() stored overlay_width_/overlay_height_, but DrawFrame passed the full target rect to DrawBitmap, so the connection-bar strip covered the whole window. When one layer is a sub-rectangle, the field recording its size exists only to be read by the draw call; if the draw path does not read it, the layer is being stretched.
Batch951 process lesson (false green, fourth time in four batches): an assertion that only checks a name appears inside a function body cannot catch a wrong expression that uses that name. `overlay_width_ * 0.5f` still contains `overlay_width_`, so the mutation stayed green. Pin the expression's shape (only whitespace between the two halves of the rect) and run the mutation before trusting any green.
Batch953 outcome: a NULL WNDCLASS background brush does not paint white. Microsoft documents that the system then leaves the background to the application, which must paint it whenever asked; RTSC never paints white anywhere. "The class has no brush, therefore an erase flashes white" was wrong and cost a round to retire - record it so it is not reopened.
Batch953 outcome: a coverage assertion must be independent of the code under test's own bookkeeping. My first partial-repaint test seeded the destination with the reference frame and only compared inside the reported rectangle, so shrinking the painted range and the reported range by one column together still passed. The working form asserts three separate things: reported-rect pixels match a full render, outside pixels still hold a sentinel, and the reported rect covers every destination pixel whose sampled source pixel lies in the dirty rect.
Batch953 process lesson: not every mutation is evidence. Growing a band's row range by one row made bands overlap and the test stayed green, because rewriting the same rows is idempotent. A mutation only proves a test works when it changes an observable: create a gap, shift an origin, drop a write. Choose the mutation direction that changes the output, not the first edit that comes to mind.
Batch953 process lesson: a round that finds no product defect must say so. Two invariants were missing tests, so the round added them and nothing else; inventing a cosmetic change to look productive would have made the drag-tearing question harder to answer, not easier.
Batch955 outcome: a function that reports "I painted exactly this rectangle" must union every sub-step's real extent into that rectangle. RenderMonitorTo painted the pointer overlay over the whole monitor, then reported only the memcpy band and the mapped-surface composite; a cursor outside both was written to the buffer and never uploaded. When you add a drawing step to a function with a present-rect contract, the present rect has to grow with it.
Batch955 process lesson: read the real declaration before writing a signature. I invented a non-existent `MonitorView`, a non-existent out-parameter on DrawCursor, and a non-existent `proto::FastPathUpdatePdu`; all three were caught only by the compiler. Memory of an API is not the API. Open the header, then write.
Batch957 outcome: sibling draw paths that share one primitive need one coverage assertion each, not one for the pair. RenderTo had the right cursor clip and RenderMonitorTo did not; after fixing the second, nothing pinned the first, so a later edit could silently drop its clip and reintroduce the same invisible-arrow defect. When a defect class is fixed at one call site, enumerate every call site of the shared primitive and assert the contract at each.
Derive the destination rectangle from the sampler that actually runs, per axis. A dirty-rectangle mapping is not a rescale of coordinates: each axis has its own kernel (coverage box while shrinking, nearest or a bilinear pair while growing), and inverting the wrong kernel can collapse a valid change to an empty interval and drop it silently. Assert with a before/after full-frame diff rather than with the mapping formula itself, so the test cannot agree with a wrong rule. Also: any assertion on wall-clock medians is a whole-machine measurement, so it must run serial or it will manufacture unreproducible failures under a parallel test runner.
Invalidate a widget only when the state that determines its pixels changed, never merely because an input event arrived. A pointer move can arrive at the input rate while producing no visual difference; repainting the whole widget for each one turns a high-rate drag into a flood of redundant strips on top of the real updates, which reads as flicker. The behavioural way to pin this is GetUpdateRect after a synchronous SendMessage dispatch: polling the message queue pumps WM_PAINT and clears the region, so a poll-based probe silently passes whatever the code does.

[batch961][断言内存"未初始化"必须可区分][CreateDIBSection 在本机返回零页，因此"新区域应为全零"这条断言无法区分"产品初始化了"与"分配器恰好给零"；两组变异中有一组仍绿，属假绿，测试已撤除。Next: 测试未初始化语义时，必须先把被测缓冲区写成一个明显的、产品不会产生的值，再由产品覆盖它；禁止依赖分配器的偶然行为。]
A failure branch that has already released its internal resources must make the object's own availability predicate agree with that, not just return an error code. Releasing the bitmap and returning false while a live render target keeps `ready()` true leaves the object claiming to work with nothing to draw into; the caller that ignores the return value (or only logs it) then fails silently every frame, which the user sees as a frozen or torn picture. Also: a comment that names which functions write a field is a claim about code, so it must list the real writers; naming a function that never touches it is a defect under the comment-is-fact rule.
Narrowing "repaint only when a state changed" is only valid after enumerating every state that determines the widget's pixels (visibility, hovered item, pressed state, content) and comparing each one. batch960 narrowed the connection bar's invalidation to "hovered button changed" and missed visibility: the top-edge reveal also changes the strip's pixels, yet a pointer over blank strip is kNone before and after, so the bar became visible with nothing requesting a repaint, and on an idle session (no remote update to trigger a frame) the strip stayed invisible until some unrelated frame change. A pixel-affecting state omitted from that comparison turns the optimisation into an invisible feature failure. Also: an assertion that depends on geometry must read that geometry after the call that changes it; reading the surface width before SetFullscreen (320) while fullscreen resizes to the monitor width made a correct repaint rect fail the test.
A change to the content of an overlaid layer must dirty exactly that layer's painted extent, never the whole surface. The pointer sprite is the clearest case: the position path had already been narrowed to a precise two-sprite box, while every shape path (default arrow, colour pointer, cached pointer, large pointer, hide) still set a coarse whole-surface flag. Dragging a window inside a remote session alternates the cursor between arrow, sizing and I-beam shapes many times per second, so each alternation forced a full-desktop rescale and RGBA-to-BGRA conversion, which at fit or downscale is the stutter the user reports. Enumerate every update path of an overlay object when narrowing one of them; two paths that change the same pixels must dirty at the same granularity. Also: a cross-line source replacement anchored on "signature + next line" is a half-open range and silently ate an adjacent guard clause; read the changed region back immediately after editing, and prefer whole-statement replacements.
Parallelism must be limited by the work available per worker, not by the number of addressable units. The banded resampler clamped its band count to the dirty band's row count, so a wide, short repaint launched one thread per row: a 1920x40 toolbar strip measured 0.83 ms serial against 1.51 ms with the automatic banding, and a 1520x40 scroll band 0.66 vs 1.29 ms, because thread creation and join dominated the resample. A full 1920x1080 frame still benefits hugely (21.9 ms serial vs 4.9 ms parallel), so the fix is a minimum work-per-band floor (16 rows) rather than disabling parallelism. The existing budget test only covered near-fullscreen shrinks, where the band count is far below the row count, which is why the regression never showed. Cover the extreme shapes of the real workload -- large and flat, narrow and tall -- before claiming a parallel path is faster, and state wall-clock assertions with their sampling rule (here: two interleaved rounds of each mode, compare the minima) and their skip condition.
Every cross-buffer row loop needs one named pitch per buffer. A conversion that copies A into B must derive A's stride from A's width and B's from B's; reusing one width for both silently skews every row once the two buffers differ in geometry, and when the smaller buffer is the source it reads past the end. The Win32 GDI present path did exactly this with the published DIB's width as the source stride too, and the two widths genuinely diverge after a failed RecreateBitmap leaves the DIB at its old size while the surface has already grown or shrunk. The sibling whole-surface conversion already kept the two apart, which is the tell that this is a local slip rather than a design choice -- when one function in a family treats a pair of values separately and another conflates them, the conflating one is the bug. Separately: a UI test that posts messages and then pumps the queue is non-deterministic about ordering and batching; dispatch with SendMessageW when the test needs a definite sequence, and if a test fails intermittently, reproduce it (one in six here) and fix the mechanism rather than re-running until green. Parsing an argument list in a structural test needs full parenthesis matching, because the nearest ')' usually belongs to an inner cast.
Hit testing answers "is the pointer over my chrome", which is not the same question as "does this input belong to me". A client-side overlay that claims every message inside its rectangle will also claim the moves and the release of a gesture that started in the content beneath it: the content froze at the overlay's edge and, worse, the remote peer saw a press and never its release, so it kept the window latched to the cursor and the drag never ended. The correct discriminator is ownership state, not geometry -- here, whether this window already forwarded that button's press. Because the same "inside the strip is mine" rule was written independently in the move arm and the button arm, fixing one left the other swallowing; the two need their own assertions so a one-sided edit shows up. When such a shared value is hoisted to be reused by several arms, delete the original computation in the same edit, or two truths can drift and the ownership test will disagree with the button actually sent. Generalised: any overlay over interactive content needs a per-input "already dispatched downstream" bit, checked before the hit test, and every arm that consults it must be probed separately.
A timeout must never be fed by event timestamps alone when the thing it guards is a continuous state. The connection bar hid itself three seconds after the pointer arrived because only movement refreshed its activity stamp, and a pointer aiming at a button is perfectly still; "no new events" meant "no interest", which is false. Any auto-hide, eviction or polling loop has to consult a current-state snapshot as well -- is the pointer inside, is the window focused, is a button down -- and stay alive if either that snapshot or the event stamp says the user is still engaged. Pass the snapshot in as arguments: the caller already knows where the pointer is, and a member copy is one more thing that can fall out of sync with reality. When such a state also needs an unset case, use an explicit has_xxx flag rather than bending a real value into a sentinel: the initial (0,0) position happens to lie inside the top strip, so a window the pointer had never entered looked like a hover and the bar would never hide at all. Finally, a mutation that does not compile is not a passing mutation: under /WX, if(false && ...) trips C4127 and dropping a parameter use trips C4100, so the suite runs the stale binary and looks green; confirm the build succeeded before reading any test result, and pick mutations that change behaviour rather than trip diagnostics.
When a function can return early without painting, every such exit must still write its output parameters, and the bug is usually that only the exit someone already noticed was fixed. The render path had three ways to draw nothing: only the "mapped interval collapsed" one wrote an empty present rectangle, and it even carried a comment explaining why leaving it untouched made the caller present the source rectangle as a destination one. The two earlier exits -- empty destination, degenerate transform -- returned silently, so the caller presented a region the call never touched. Either enumerate every return in a function and check the output parameters at each, or make the empty result the single thing the exits all funnel through; fixing the one the comment mentions is not fixing the class. A test fixture for "did not write its output" must also preset a value that cannot be empty by construction, independent of the parameters under test: deriving the preset rectangle from the source size collapsed it to an empty rect in the zero-source case, the assertion was vacuously true, and a mutation survived until the preset became a constant with a non-empty guard. And before reasoning about a geometry type, read its definition: this Rect is half-open {left, top, right, bottom}, so assuming {x, y, w, h} silently halves every derived area. Finally, a GBK console renders correct Chinese source as replacement characters; establish encoding damage by codepoint inspection, never by what the terminal shows.
Hiding one indicator because another replaces it is only safe when the replacement is actually there. The fullscreen client cleared the system cursor over the whole client rect on the assumption that the session always composites its own pointer, but a server may hide it (TS_PTR_NULL_ATTR) or not send any pointer shape at all, and SetCursor(NULL) removes the cursor from the screen outright -- the window then had no cursor whatsoever and looked unresponsive. The pipeline already answered the question (cursor_visible(), has_pointer()) and nothing in production asked it, so the window had to guess; a computed state that no one queries is the same as a missing one. Wire it through with a default-safe virtual hook: the no-op default keeps backends that never draw their own pointer on the system arrow, which is already correct for them, and only the backend that needs the distinction overrides it. Two assertions are needed, one for the policy and one for the wiring -- the wiring test must require the value to come from the pipeline rather than a constant, or a hardcoded true passes as a fix. When mutating such code under /W4 /WX, do not delete the parameter use: that trips C4100, the build fails, and the suite silently runs the stale binary looking green; short-circuit the operand to a constant instead, which changes behaviour and still compiles. And anchors made of comment lines can swallow the neighbouring comment block, so read the region back after inserting next to one.
A gesture that one layer takes over must be released by exactly the event that ends it, and nothing else may clear the in-progress flag: mode, zoom, or focus changes can stop later moves from doing anything, but if they erase the flag the eventual release looks like a brand-new click, gets forwarded downstream, and the peer sees a button-up whose button-down it never received. Here the pan gesture's press was consumed at zoom > 1, six different zoom/fit branches cleared dragging when the zoom returned to 1:1, and the release then escaped to the server. The lesson generalises: grep every write to such a flag and ask of each whether it is genuinely the terminator of the state; the ones that merely change mode are the suspects, and the functional tests usually only exercise the happy path, so they never question them. Test the invariant on both sides -- the release of a consumed press must be consumed, and a release with no outstanding press (a second release, or a press at 1:1 that the view never took) must be passed through -- otherwise an implementation that always returns true also passes. And when injecting a mutation, re-locate the anchor by content instead of reusing line numbers: deleting six lines earlier moved the target onto a comment, the mutation silently did nothing, and the suite looked green for the wrong reason.
A press that a local overlay consumes makes the overlay the owner of the whole gesture, and that ownership has to be recorded separately from the buttons the peer knows about. Two masks, two meanings: one for "the server saw this down, so it must see the up", one for "the server never saw this down, so it must never see the up" -- and the synthesis path that invents missing releases may only walk the first, or the fix for a swallowed press becomes a phantom release. The same failure shape shows up in unrelated layers, so after fixing one, go looking for it in the neighbours: a consumed beginning with no consumed ending. Here it was a pan gesture whose release escaped to the server, and an overlay whose press was swallowed while its release was forwarded; nothing shared between the two files but the shape. When injecting a mutation, make sure it actually changes the decision: a condition short-circuited to true is a rewrite, not a mutation, and a form that trips /WX (a constant condition under C4127) fails to build, so the suite runs the old binary and reads as "not red" while nothing was tested. Use a comparison that is never true but still evaluated.
A remembered pointer position is time-limited state, not a fact that stays true: once the pointer leaves the window, the last coordinates describe nothing, and a consumer that reads them as "the pointer is here right now" will keep behaving as if it were. Leaving through the top edge -- which is exactly where a reveal-on-hover strip lives -- parks that stale coordinate inside the strip, so the strip's own tick treats it as a resting pointer forever and its auto-hide timer never expires; the dark bar then sits permanently on top of the remote picture. The platform only delivers the leave notification on request (TrackMouseEvent with TME_LEAVE, consumed by the first leave, so it must be re-armed on every entry), and invalidating the position has to invalidate everything derived from it in the same place: a hovered-slot highlight left set is invisible to a repaint gate that fires only on change, so the button stays lit with no pointer over it. The general rule: for every "current" input state there must be an event that ends it, and every derived visible state must be cleared on that same path.
A "did this change since last time" comparison needs one remembered value per thing being observed. The render loop kept a single remembered viewport size and compared it against every window in turn, which is correct only while there is one window; with one window per monitor the pair was overwritten by the first window and then disagreed with the second, and back again on the next pass, so the loop reported a change on every iteration and the whole-desktop repaint ran at the frame cap forever on a session that was not changing at all. Two consequences follow. First, when such a shared value is also read by someone else, that reader must name the member it actually meant -- the Display Control request wants window zero's size, not "whichever window the loop touched last" -- so splitting the state means enumerating its readers, not just its writers. Second, when the collection is replaced wholesale (the multi-monitor rebuild destroys every window and creates new ones), any state keyed by member index has to be cleared in the same place, or a new window whose size matches a destroyed one is reported as unchanged and never painted.
Whether a glyph can be drawn is a property of the font, not of the character: a code point can be perfectly valid Unicode, have an obvious meaning, and still be absent from the face the control selected, in which case GDI paints an empty box. Three of the connection bar's four button glyphs were in that state, so the strip showed three blank squares and read as broken chrome. The rule that follows is to ask the runtime font rather than trust a table: GetGlyphIndicesW with GGI_MARK_NONEXISTING_GLYPHS against the same HFONT the paint routine builds, which means the constants have to live outside the paint call so a test can hand them to the real HDC. Replacing a missing symbol also has to be measured, not guessed: the obvious near neighbours were missing too, and only a candidate sweep distinguished the ones the face actually carries. Probes used for that sweep are throwaway; what stays is the constant header and the coverage test.
A contract that says "these three events are all consumed" has to be verified one event at a time, because fixing the one that was reported leaves the others silently broken. The pan gesture's press, moves and release were all documented as consumed, and the release was fixed first; the moves still escaped, because the code decided "is this still my gesture?" and "can I pan right now?" with the same expression. That expression is recomputed from the current zoom on every event, so a fit or preset command in the middle of the drag made it false and the move handler answered "not mine" -- forwarding a stream of pointer moves with no button-down to a server that never saw the press. Ownership of a gesture is decided when it starts; whether its action is still possible is decided now. Those are two questions, and a false answer to the second must not change the answer to the first. The same round also cleared a suspected performance direction with a measurement rather than an argument: the resampler looked expensive, and a probe showed every scale ratio from 1:1 down to 50% and up to 150% finishing in 0.59-1.12 ms, well inside the 16.7 ms frame budget, so it is not the bottleneck and was left alone.
A query that another layer consumes as permission to act must carry every precondition that layer needs, not just the half the query owns. The window backend turns a true answer from the pointer-visibility query into SetCursor(NULL), which removes the system arrow because the session is supposed to be painting its own; the query only checked that a pointer STYLE was known, while the painter also needs a POSITION. A server that sends the shape before the first position therefore left the client area with no cursor at all -- the local arrow gone, the remote sprite never drawn. The same round found the mirror-image defect in the position handler: the pointer coordinates start at (0,0), which is a perfectly legal place for a remote pointer to be, so the first update of exactly (0,0) compared equal to the default, reported nothing, marked no dirty rectangle and never reached the screen. A default value that also lies inside the real domain cannot double as a "not set yet" sentinel; that distinction needs its own flag. Tightening the visibility rule also invalidated six existing assertions that had encoded the old looser meaning, and each had to be re-read and re-decided rather than mass-edited.
A feature documented as "force" has to be proven to still win after the whole startup sequence, not merely that the assignment ran. The viewport override was applied before the session came up and printed its confirmation line, and then two later paths -- the initial fit to the granted desktop and the render loop's desktop-size-change branch -- both called the resize unconditionally and replaced the forced size with the negotiated one. The log never contradicted itself, so the only evidence was the surface size at the end. When a decision like "should the window follow the server's size" is written in more than one place, fixing the place that shows up in the log leaves the other one in charge: enumerate every write to the value before adding the guard. Diagnostic output also has to print each quantity it means to distinguish; the summary line showed source size and scaled size but not the window size, so a forced 1280x720 window still printed "3840x2160 -> 3840x2160" and read as a failed fix, while the non-black pixel count was the actual proof.
Whether a piece of input handling belongs behind a mode branch depends on what it changes, not on where it was first written. The zoom presets, fit and the Ctrl+wheel step change the LOCAL view -- title, menu ticks, the graphics transform -- so they are window commands that must run in every mode; only the coordinate mapping (which monitor's client area the pointer is in) is mode-dependent. The whole block had been written inside the single-window branch of the dispatcher, so under /multimon the "缩放" submenu and the fit toggle did nothing, and the unconsumed command fell through to the send path where a kUiCommand encodes to nothing. Two structural assertions came out of it, and they have to be separate: one for POSITION (the handler must be reached before the mode branch) and one for COUNT (the handling block exists once, not duplicated into both branches). Merging them into "the call appears once" was wrong, because the Ctrl+wheel and plain-event arms of a single if/else legitimately contain two calls; the guard has to count the block that does the work.
A channel that says "injected: 1" has only told you that it accepted the request, never that the effect happened. The debug input channel parsed a UI-command event, queued it with the pointer and key events, and answered success -- but that queue is drained straight into the remote-input encoder, which deliberately turns a UI command into nothing. Every menu and mode control was therefore unverifiable end to end, and the failure looked like success from the outside: the user's report that the controls "have no effect" could not be reproduced or refuted by automation at all. The two halves of the fix belong together -- teach the channel to express the command type (it could only express keys, pointer, wheel, Unicode and relative moves), and route that type to the dispatcher that owns menus instead of to the encoder. Then prove it the only way that counts: read the state, inject, read the state again (zoom=1 fit=true -> zoom=2 fit=false). Treat "accepted" and "applied" as separate facts everywhere, and when a category of input cannot be expressed at all, record it as unverifiable rather than as absent of defects.
A claim that "the tests pass" only counts when the test can fail. I wrote a guard that checked the source contained `ResizeToContent`; the code defined the function and never called it, so the dialog stayed clipped while the guard read green. The screenshot is what caught it: measured window height 259 against a layout that needed 317. Two lessons. First, a structural guard must assert the CALL, not the symbol -- a definition is not an effect. Second, the cheap way to falsify a UI claim is to measure the artifact the operator sees, not to read the code that was supposed to produce it: pixel colour, window height and clipped text are all directly checkable when a desktop is available.

The other lesson is about honesty under measurement: I had asserted a caption contrast defect (1.28:1) and the measurement said 4.54:1, so the claim was wrong and I withdrew the test rather than reshaping the fix around a defect that did not exist. Measure first, then claim; when the measurement disagrees with the theory, the theory loses.

Owner-draw is the only mechanism that recolours a Windows menu bar; every declarative route is a dead end, and two of them cost a probe each this round. uxtheme's SetPreferredAppMode (ordinal 135) with FlushMenuThemes (136) left the bar #FFFFFF in both light and dark mode, and MENUINFO's MIM_BACKGROUND with ordinary MF_STRING items left it #FFFFFF too. Only AppendMenuW with MF_OWNERDRAW, plus MIM_BACKGROUND for the strip, produced a measured #1E1F24 bar with light labels on a real window. The corollary matters for every future UI claim: when the platform has a documented-looking declarative switch, do not adopt it because it reads like the right thing; paint the pixels and measure them, because the theme API silently accepted the call and did nothing.

An owner-drawn menu item loses the two things the menu system used to draw for it, and each one fails in a different way. GetMenuStringW stops returning the label (it returns the item-data pointer) so any code or test that locates an item by its text silently finds nothing, and CheckMenuItem stops drawing a tick so a checked mode control looks unchecked. Both have to be moved into the item record: the label, the id and the checked flag live in a struct whose stable address is the HMENU item data, the retitle path writes the struct and then calls DrawMenuBar, and the draw handler paints the tick itself. Whenever a control is handed to owner-draw, enumerate what the system used to render for it and re-implement every one.

A structural source test cannot protect a rendering decision, and the mutation is what proves it. The guard that asserted "MIM_BACKGROUND, WM_MEASUREITEM and WM_DRAWITEM appear in the file" stayed green when MF_OWNERDRAW was deleted from both AppendMenuW calls, i.e. under exactly the mutation that restores the white bar the whole batch exists to remove. Presence-of-symbol tests survive edits that keep the symbols and change the behaviour, which is the common case when the symbol is a flag rather than a call. Add a behavioural assertion in the same test: get the real HMENU, read MIIM_FTYPE on every item, require every non-separator item to carry MFT_OWNERDRAW. That mutation then goes red, and it keeps working whatever the drawing strategy becomes.

Rendering claims need a pixel assertion, and the cheapest honest one is to drive the real message into a memory DC. SendMessageW(hwnd, WM_DRAWITEM, ...) with the item data the menu itself returned into a CreateDIBSection seeded with a colour the code can never produce gives three independent facts at once: the plate colour at a column beyond any glyph, the presence of light pixels anywhere (which fails when the text colour reverts to black, the 1.28:1 defect), and the absence of the seed colour (which fails when the fill is skipped). Both colour mutations went red against it -- text to #000000 failed the light-pixel count, plate to #FFFFFF failed the exact plate comparison -- while the source-string tests stayed green for both.

A test that passes sometimes is a broken test, not a flaky environment. window_win32_connection_bar_restore_exits_fullscreen carried a comment saying it failed about one run in six because PollEvent pumped the queue and could deliver a reveal motion ahead of the command; by this round it failed half the runs (4 of 8). The fix is to stop asserting on the first event and drain until the command arrives, asserting that it did: the property under test is "the click raises the restore command", not "the command is the first thing queued". Run a suspected-flaky test in a loop (eight runs) before and after, and report the counts rather than a single green.

The PowerShell 5.1 codepage trap generalises from memory files to edit scripts: any .ps1 without a BOM is decoded as ANSI (936 on this machine), so a Chinese literal used as a search anchor arrives corrupted and the replacement silently reports ANCHOR MISS or matches nothing. Two workable forms: locate by ASCII content (a line-number range, or a unique English marker such as an injected comment), or keep the new text in a UTF-8 file written by the editor and have the ASCII-only script read it with [System.IO.File]::ReadAllText. Editing tests/test_ui.cpp this round took four failed attempts on corrupted anchors before switching to line ranges.

A layout computed from two independent formulas will drift, and the drift is invisible until you look at the pixels. The failure dialog sized its window height from a line estimate over the message and its card's bottom edge from `client.bottom - pad - button - pad`; at 120 DPI with a one-line detail the body rectangle came out top 91, bottom 44 -- inverted -- and DrawTextW silently draws nothing into an inverted RECT. The dialog looked like it had worked: title present, card present, no reason for the failure. The rule is one derivation chain: card height from the content it must hold, card bottom from that height, body from the card, client size from the button that hangs under it. A second formula for the same quantity is a defect even when both are "obviously" right, because nothing keeps them equal.

Text height cannot be estimated from a character count. The first repair of that dialog replaced the two-formula bug with an average-advance estimate, and a real window showed the estimate was wrong: "getaddrinfo failed for averylonghostnamethatwilldefinitelywrapintotwolines.example.invalid" wraps to three lines at the body column, the estimate said two, and ".invalid" was clipped. Proportional faces have per-glyph advances; only the platform's own measurement is authoritative. Use DrawTextW with DT_CALCRECT | DT_WORDBREAK at the same font and column width the paint call uses, and keep the column width in the result so a test can re-measure independently.

A size assertion that compares two quantities derived from the same variable is not a guard, and this is the third time the same shape produced a false green in this project. `body.height() >= required_body_height` stayed true when the mutation shrank `required_body_height` to a quarter, because `body.height()` was built from it. The test has to compute its own trusted value: create its own DC, its own matching font, run its own DT_CALCRECT, and compare the layout against that. Then the estimate-vs-measure mutation, the ignore-the-measurement mutation, the ignore-DPI mutation and the inverted-rectangle mutation all go red. When writing any `assert(a >= b)`, first ask whether a and b can both move together.

Reading window geometry across processes needs the reader to be DPI-aware, or the numbers are virtualized. A non-DPI-aware PowerShell read `GetClientRect` on a 120-DPI dialog and got 460 logical pixels for a 575-physical-pixel client, which briefly looked like a second scaling defect. Measuring the physical pixels in a screenshot (the button came out 120x42, i.e. the 96-DPI design size times 1.25) showed the dialog had scaled correctly all along. Prefer measuring the artifact -- the screenshot -- over querying a foreign window, and when a measurement disagrees with the visual result, check the measuring instrument before writing a fix.

Mutation testing under /W4 /WX has two traps that both read as "the mutation did not go red". Deleting the only use of a local or parameter trips C4189/C4100, and writing a constant condition trips C4127; the build then fails, the suite runs the previous binary, and the result says nothing. The usable form changes a value while keeping every symbol live (a different colour constant, a hard-coded line count that still consumes the input, a never-true comparison that is still evaluated). Read the build line before reading any test result, and count the mutation as evidence only when the build succeeded.

String-assembly hygiene: in PowerShell 5.1 a single-quoted string does not expand backtick escapes, so `'\r\n'` inserts a literal backslash-r instead of a newline and produces `#include \` plus a dangling line. Build CRLF as [string][char]13 + [string][char]10, and after any programmatic splice read the edited region back and print it line by line -- the compiler error arrives many steps later and points at the wrong place.

A send path whose signature cannot report failure will keep pushing data into a dead transport. CliprdrClient's chunk loop took `void` senders, so a 14 MB clipboard (measured: DeviceIndependentBitmap 14,131,252 bytes) was fragmented into ~8800 channel chunks and every remaining chunk was handed to a socket that had already closed: 8713 failed writes, one synchronous log line each, and the render loop fell from 694 fps to 1.1 fps while nothing on screen had changed. Clearing the clipboard restored 694 fps. rdpdr and rdpsnd already used a `bool`-returning ReliableSendFn and stopped on failure; cliprdr was the one channel that had been left with the fire-and-forget form. When a family of senders shares a contract, the member whose signature cannot express failure is the defect even if it has never failed yet.

Count numbers must be divided by the quantity they index before they mean anything. 8713 failed writes looked like a retry loop, but 8713 was almost identical in a 10-second run and a 600-second run, so it could not be per-iteration. Dividing the payload size by the count gave 1621.9 bytes per write, matching one 1600-byte channel chunk plus its header, which identified the truth: one message fragmented into 8800 pieces, not thousands of messages. A counter without its unit is not evidence.

Performance claims need a paired measurement inside one live session. After the fix some runs still showed 5-7 fps, which looked like the fix had failed; in those runs the synthetic server's `--seconds` budget had expired, so the session was already dead and each channel failed once before stopping (3 total). The decisive evidence came from switching only the clipboard inside a single living session: 726 fps with an empty clipboard and 723-732 fps with a 13 MB bitmap, writeFail=0 in both. Changing one variable in one session is the only way to attribute a frame-rate difference; comparing two separate runs confounds process start-up, server lifetime and machine load.

Restoring a source file from a backup has two failure modes, and both look like something else. It can revert the round's own later edits (a main.cpp restored from a pre-instrumentation backup also lost the cliprdr wiring added afterwards), so grep for the symbols the round introduced instead of trusting the backup. And Copy-Item preserves the backup's modification time, so ninja reports "no work to do" and the previously built -- possibly mutated -- binary keeps running: that produced a round of "the fix broke rdpgfx_client" that was really "the build never re-ran". After any restore, force LastWriteTime forward and confirm the build log rebuilds the object before reading a test result.

A blocking send() with no timeout is a UI freeze waiting to happen, and the block is not where CPU time is. When the peer stops reading, the kernel send buffer and the peer's receive window both fill and send() parks with zero CPU. The process then shows Responding=False while the stack sits in WS2_32!send, so every CPU-based diagnosis ("it is not busy, so it must be waiting on a message") points the wrong way. Bound the send the same way Read is bounded, and bound the STALL rather than the transfer: restart the timer after each accepted byte so a slow-but-alive link keeps writing while a peer that stopped draining is abandoned within one slice.

A socket that reports "connection established" says nothing about whether the peer is draining. The symptom "the window hangs when I drag something" reproduces with the server process merely suspended: the TCP connection stays ESTABLISHED, the client keeps sending input, and only the blocked write reveals that the peer is not reading. Suspend the peer process when reproducing a hang; closing it produces a clean disconnect instead and hides the defect.

A reproduction that returns quickly has not reproduced anything. The first version of the stall test wrote 24 MB in one call and finished in 0.2 s with success, because the loopback kernel buffer swallowed the whole payload and send() never had to wait. The test only went red once it wrote 4 MiB chunks in a loop up to a 1 GiB ceiling, which is guaranteed to exceed whatever the kernel can absorb. Before trusting a red/green pair, prove the failure precondition is actually reached: a "green" that never entered the failing state is indistinguishable from a fix.

Grep the debug channel's own return value before reaching for pixels. `ui thread did not answer` from /debug is itself the finding: it means the command was queued and the UI thread never drained it, which localises the fault to the UI thread and rules out the HTTP layer. Iterating on screenshots and synthetic mouse input to diagnose a hang is slower and cannot see the state that matters.

When an interface contract changes, change every implementation in the same batch. Transport::Write gained a bounded-stall guarantee, which makes the POSIX implementation's unbounded send() a contract violation even though nothing on Windows exercises it. A defect fixed in one backend and left in the sibling is two defects: one visible, one scheduled.


A modal dialog that pumps with GetMessageW blacks out every asynchronous client of the UI thread, and the symptom looks exactly like a hang. The debug channel's queue is fed by an HTTP thread that posts no window message, so GetMessageW never returns to drain it: measured on a live session, every /debug request answered "ui thread did not answer" for the entire time the help dialog was up, while /health (which never touches the UI thread) kept answering. Closing the dialog restored the channel within a second and frames resumed, proving the session had been healthy throughout. Any UI owner of the message loop must keep draining asynchronous work: PeekMessageW plus a drain step plus a small sleep, which the connection dialog had already been doing.

A refusal and a timeout must not look the same. Both dialogs now answer queued commands with "a modal dialog is open; only dialog commands are available" instead of letting them expire. An operator can then tell "the UI is modal" from "the UI is wedged", and automation can decide to close the dialog instead of retrying. When a subsystem cannot serve a request, make it say so explicitly; silence that eventually times out is indistinguishable from a fault.

Verify a control's effect by reading its state before and after, never by looking at the screen. Running the whole set through /debug -- 13 zoom presets, fit, fullscreen, smart card, Win-key cycle, resize -- proved every one of them applies and reports the change, in one pass each, where screenshots had previously suggested vagueness. State round trips are the cheapest honest proof that a UI control is wired.

Exclude your own harness before calling something a product defect. Launching the GUI with Start-Process -WindowStyle Hidden made the main window report visible=false after a modal dialog closed, which read as "the window is destroyed and never comes back". Relaunching without that flag showed the main window visible the whole time: the hidden start had suppressed the first ShowWindow. When an observation contradicts the rest of the evidence, suspect the instrument first.

The client claimed support for the server's frame boundary and then discarded it, which is worse than never claiming it. BuildDefaultClientCapabilities advertised the Surface Commands set with FRAME_MARKER, ParseSurfaceCommands decoded the marker, and ApplySurfaceCommands skipped it with a comment saying it carried nothing to blit. So the one piece of information that says "this picture is not finished yet" was parsed and thrown away, and every Set Surface Bits that landed marked the surface dirty immediately. The render loop could then present the top half of a new frame over the bottom half of the old one. That is the horizontal tear the user described, and it survived fixes to throughput, blocking sends and modal dialogs because none of those was the cause. When a capability is claimed, every flag in it must have a consumer; a claimed-but-ignored flag is a silent promise to the server that the client will behave in a way it does not.

Partial updates are not the same as a complete picture. Marking a dirty rectangle the instant a bitmap lands is right for an unbatched server and wrong for one that groups bits into a frame, and the difference is invisible in the pixels until you watch a half-updated region. The fix belongs in the pipeline, not in each consumer: withhold the dirty rectangle while a frame is open so a caller that only reads dirty_region() cannot present half a frame, and publish the union at END. The pixels still land immediately because the surface is the accumulation buffer; only the publishing is deferred.

Boundary markers come in four flavours, and treating the extras as unknown turns them into a stall. FRAMEACTION has BEGIN and END, but also FIRST and LAST for a frame that is also the first or last of a sequence; a client that only understood BEGIN/END would leave a FIRST-opened frame open forever, and since the pipeline now withholds publishing while a frame is open, that failure mode is a permanently frozen picture rather than a cosmetic glitch. Enumerate every value of a boundary enum before deciding what "unknown" means.

A lost END must publish, not discard. If a BEGIN arrives while a frame is still open the server dropped a marker; publishing what accumulated keeps those pixels visible, while resetting and dropping them loses an entire frame. Both halves of that decision need their own test, because the natural implementation (reset the accumulator) is the wrong one and looks tidy.

Do not add defensive checks inside an internal function whose caller already guarantees them. I first wrote `if (cmd.data.size() < 6)` for a short Frame Marker, but ParseSurfaceCommands only emits a marker after consuming exactly frameAction(2)+frameId(4), so the branch was unreachable; it also made the test that was supposed to cover it impossible to write honestly, and the test failed by never reaching the guard. The failure was informative: it told me the guard was in the wrong layer. Trust the parser's contract at the consumer and put length checks where the bytes come from.

A fix placed at one caller is not a fix on the path. Batch 987 made the fast-path Frame Marker hold its dirty region, and put the hold inside ApplyOneSurfaceCommand -- the one function that handles Set Surface Bits. Every other writer of "these pixels changed" bypassed it: RDPGFX SolidFill, primary orders, pointer updates, and mark_all_dirty. All of them route through MarkDirtyRect, which was the single choke point the whole time. Moving the hold there (and moving the old merge body into PublishDirtyRect) made every update type obey the frame boundary without any caller having to know frames exist. When a rule must hold for a class of events, put it where the class converges, not where the first failing member was found.

"Parsed, dispatched, nobody consumes" is a defect shape that reappears under a different protocol name. Batch 987 found it in the fast-path Frame Marker; batch 988 found the identical shape in RDPGFX, where main.cpp had wired START_FRAME and END_FRAME to empty lambdas. Searching for the semantic (a boundary that groups updates into one picture) rather than for the protocol name (TS_FRAME_MARKER) is what surfaced the second instance. After fixing a semantic bug, grep for every protocol primitive that carries the same semantic.

A container that is declared, cleared and iterated but never filled is dead code that reads as working logic. frame_regions_ had a clear() at frame start and a merge loop at frame end and no push_back anywhere, so it always merged nothing. It passed review because every line around it was plausible. Check the write side of a collection before trusting the read side.

The MSVC environment lives in the build script, not in the shell. Running ninja directly in the build directory fails with a missing cstdint because INCLUDE is only set after vcvars inside the .ps1 wrapper. All builds go through the wrapper; a bare ninja run is only good for asking whether anything is out of date.


## Batch989：系统“另存为”对话框把整条 /debug 通道黑掉

Batch 986 fixed two modal dialogs and missed four more of the same shape. The
help and connection-info dialogs own the message loop with GetMessageW, so the
render loop stops draining the debug queue -- and the fix taught those two to
drain. The two save commands (kCmdSaveScreenshot / kCmdSaveConnectionFile) reach
GetSaveFileNameW, a SYSTEM dialog with its own modal loop, so the same blackout
came back through a different entry point: measured 6963 ms and
"ui thread did not answer" for every /debug request while it was up, which is
indistinguishable from a hung UI.

The gate already existed: SetModalReportsAllowed() is false whenever
--ui-debug-port is set, precisely so an automated run never blocks on a dialog
nobody will dismiss. The save commands were simply not using it. They now
resolve the path with DefaultSavePath(directory, name) under that same gate and
keep the interactive dialog otherwise, so one rule covers every modal.

Add a unit test for the pure join (including the doubled-separator case and the
empty-half cases), and the mutation that flips `||` to `&&` goes red on two
assertions while the end-to-end gate mutation reproduces the blackout exactly.

Verified end to end: before the fix a save command followed by a ping reported
6963 ms / "ui thread did not answer"; after it, 2020 ms / pong, with both the
BMP and the .rdp written to disk.



## Batch990 复盘

### 被推翻的旧结论
- 旧结论：“`zoom > 1` 才需要平移”是对的。**推翻**：`zoom > 1` 蕴含溢出，溢出却不蕴含 `zoom > 1`。1:1 在小窗口里同样溢出。
- 旧结论：“1:1 溢出时让左键平移”是自然设计。**推翻**：端到端取证显示 `/debug` 鼠标默认转发远端，左键在 1:1 是远端点击；吞掉它会让远端桌面无法点击。

### 新原则（可跨任务复用）
- **蕴含方向**：若 A⇒B 而 B⇏A，禁止用 A 当 B 的判据。判据必须由几何/数据本身推出。
- **代理变量**：任何“用一个开关代表一种状态”的代码，必须写清该开关能覆盖的全部取值，并列出它无法表达的组合（这里是“1:1 且溢出”）。
- **锚点判定按轴独立**：单轴的适配（居中）与溢出（左上）是两个独立结论；一个合并的布尔量必然在“一轴溢出、一轴适配”时出错。
- **手势按钮归属**：本地消费某键的按下，就必须消费其请求周期的全部事件；反之，若某键在默认视图属于远端，禁止为了本地便利而吞掉它。改交互语义必须回看默认转发路径。
- **调试通道必须能驱动本地路径**：只能注入远端输入时，任何客户端视图行为都无法自动化验证；需要显式的“本地投递”开关，且默认保持生产语义。
- **端到端先于定案**：单测能证明函数行为，不能证明交互设计对用户可接受；本轮正是端到端推翻了左键方案。

### 结构性缺陷模板（复发项）
- `ViewTransform::pan_x/pan_y` 曾“声明 + 注释 + 零读写”。检查清单：新增字段必须找到写入点与读取点，否则删除（V8）。
- 源码文本断言（`test_view_size_tracker.cpp` 读 `main.cpp` 做结构校验）在签名变更时必然过期；改签名必须同步 grep 这类锚点。

### 未验证（延续）
- 真实 RDP 主机撕裂观感（需可达主机 + 凭据）。
- `/multimon` 端到端（合成服务端只支持单显示器）。


## Batch991 原则

- **吞吐推算不能代替时序取证**：从“16KB/读 × 300 读/秒 > 5.2MB/帧”推出“排空无收益”是对的，但反过来用“16KB/读 < 5.2MB/帧”推出“必然撕裂”是错的。带宽与呈现时序是两个量，必须分别测量。
- **每轮一次的读循环已足够快时，问题不在读粒度**：loop 300+/s 说明读不是瓶颈；瓶颈应在呈现路径（Invalidate/Paint 异步、双缓冲、远端重绘节奏）。
- **不可用不可靠锚点改写整文件**：`IndexOf` + `Remove` 在锚点重复或为空时静默删除大段。修改只能用 edit 工具或唯一锚点 Replace，且改后核对 `git diff --stat` 与文件行数。
- **变异体必须能编译**：`/WX` 下未使用变量会让变异体构建失败，测试跑的是旧二进制，结论无效。变异必须保留变量使用并确认构建成功。
- **假传输必须产生合法 PDU**：只返回字节数不写缓冲会让解析失败，把“成功路径”测成“错误路径”。且 `MakeDriver()` 处于未协商态，fast-path 数据会被当 X.224 拒绝。
- **记忆文件末尾必须有换行**：仓库里有测试断言 `.opencode/*.md` 最后字节是 0x0A；追加后必须校验。
- **协议没有的字段不能假设存在**：经典慢路径 `TS_GRAPHICS_UPDATE` 无帧起止标志，想在客户端合并一帧必须有别的判据（时间窗/带宽窗/显式长度），不能假装有边界。


## Batch992 原则

- **注入回执不等于效果**：`ok:true,injected:1` 只证明事件入了队列。判定 UI 控件“有效果”必须读状态并对比（注入 → state → 断言变化）。
- **区分“诚实拒绝”与“设计错误”**：模态对话框回 `a modal dialog is open` 是诚实（batch986 有意为之）；错的是“在无人值守模式下弹模态”。判据：该模态在 `--ui-debug-port`（无操作员）场景是否应该存在。
- **自动化闸门必须覆盖全部模态入口**：`ModalReportsAllowed()` 已存在，但新调用点不知道它，等于没有闸门。新增模态调用前必须 grep 该闸门并复用。
- **引用结构体字段前必须读其定义**：`SessionInfo` 全是格式化字符串，没有 `port`/`desktop_width` 之类的数值字段；靠编译器抓错是最后一道，不是第一道。
- **备份文件名必须带批次号与时间戳**：复用旧名会覆盖上一批次的可回溯证据。


## Batch993 原则

- **“循环到条件满足”必须核实条件在真实规模下可达**：PumpDrain 形状正确，但 max_reads=64 只覆盖一帧 342 个 PDU 的 19%。实现“排空”前必须算出一帧的真实份数。
- **小样本通过不等于边界正确**：1280x1024 一次静默就够，1920x1080 则需要两次（一帧跨两次突发）。规模放大后必须重测。
- **兜底阈值的量纲必须与被保护的量一致**：防“永不呈现”要数缺了多少画面，不能数毫秒；毫秒阈值会在大重绘内部触发，把缺陷带回来。
- **体积不能充当完整性的代理**：`drained_bytes >= frame_bytes` 在压缩流上必然误判。完整性判据必须来自协议事实或时序事实。
- **协议没有的东西不能假装有**：慢路径无帧边界时，只能承认“边界是经验判据”，并如实记录其局限（此处为两次连续静默）。
- **诊断代码要先进后出**：`pump:` 临时诊断是定位二层根因（一次静默不够）的唯一证据来源，定位完必须删除，不能留成噪音。


## Batch994 原则

- **协议常量的数值必须有独立于代码的断言**：只比较 `flags & kMyConstant` 的测试，
  在常量本身错误时依然全绿。必须以权威表的字面值作绝对断言（本批 0x12）。
- **命名相似不等于同一套编号**：Surface Command type id（0x1/0x4/0x6）与
  Surface Commands capability flags（0x2/0x10/0x40）描述同样三个命令但编号不同。
  混用会产出对端不认识的位，且不会报错，只表现为“功能静默不生效”。
- **“未实现”的断言必须读完整调用链**：命名里没出现的关键字（kFrameMarker 在
  surface.h、而能力在 capabilities.h）会让推测得出相反结论。
- **精确边界优先于经验判据**：协议给了帧边界就必须用它，经验判据只作为
  对端不发边界时的兜底。两者叠加会平白增加一帧延迟。
- **兜底计数只能统计“真正被拦下”的轮次**：条件写宽了（`!protocol_ready` 而非
  `!(ready || heuristic_ok)`）会让兜底在正常会话中触发，把门控刚拒绝的
  局部帧强行呈现。单测抓不到，必须有端到端 dirty 尺寸证据。
- **edit 工具会改变 CRLF 文件的行尾**：改完必须复检 CRLF/LFonly 计数并整文件转回。


## Batch995 原则

- **同类缺陷必须扫完整个接口，而不是只修刚发现的那一处**：`capabilities.h` 里两处
  常量用错编号，相隔 20 行。修完第一处就收手等于半修。
- **测试与实现矛盾时，先判定哪一边符合规范**：`default_client_capabilities_omit_
  server_only_sets` 断言“不宣告 fast-path”，实现却一直在宣告，而规范要求必须宣告。
  默认测试正确会掩盖实现缺陷，也会把缺陷固化。
- **常量断言必须经过 volatile 承载**：`/WX` 下编译器折叠常量条件会触发 C4127，
  断言根本编译不过、更跑不到。
- **改协议常量前先 grep 测试里的字面期望**：`tests:241` 把 0x0400 写死成期望，
  不一起改就会出现“修完常量后测试反而变红”的假信号。
- **伪差异要区分“影响面”**：同一个错误常量，客户端路径写的是字面量所以真机不受影响，
  但服务端路径用了常量所以合成服务端受影响。修的时候要逐个调用点追溯 (V7)。


## Batch997 原则

- **宣告能力即承担双向义务**：能力集不是单方面声明。宣告 Surface Commands 就意味着
  必须回应 Frame Marker；宣告 Frame Acknowledge 就意味着必须真的发 ACK。
  只做接收侧语义、不做应答侧语义，会在协议层被对端判为失能。
- **协议字段断言必须落在线上字节**：`header.field == Enumerator` 在枚举出现重复值时
  恒真。必须断言偏移与原始字节值（本例 wire[14]==0x38）。
- **结构体偏移必须按 parse() 的读取顺序逐项累加**：凭记忆算偏移会漏掉变长/定长字段
  （此处漏了 2 字节 uncompressedLength）。
- **协议动作落地要核验三件事**：能力宣告 + 构造 PDU + 调用点。缺任一即“零引用未落地”。
- **edit 工具会整文件改写行尾**：CRLF 文件编辑后必须对比 HEAD 基线的 CRLF/LFonly 计数，
  必要时整文件转回；`git diff --stat` 只显示新增行并不能证明行尾没被改写。


## Batch998 原则

- **枚举标了权威条款号不代表值对**：`surface.h` 注释写着 `[MS-RDPBCGR] 2.2.9.2.1`，
  值是 BEGIN=0x0001/END=0x0002，规范是 0x0000/0x0001。条款号存在只证明有人查过
  章节，不证明抄对了值。协议常量必须逐值对照原始表格，不能靠注释里的引用自证。
- **测试用枚举构造输入等于把缺陷烙进测试**：`FrameMarker(kFrameActionEnd)` 会随
  枚举一起错，所以 6 条测试一起绿也证明不了值是对的。凡是"值本身可能错"的常量，
  必须有一条测试用字面线上值（0x0000/0x0001）构造输入。这与 batch997 的
  "断言要落在线上字节"是同一原则的两端：输入端和断言端都不能经过枚举。
- **凭直觉补不存在的协议值会造出更坏的分支**：FIRST=0x0003/LAST=0x0004 完全不存在
  （0x0002/0x0003 是 surface command 空洞，0x0004 是 Frame Marker 的命令类型）。
  这些分支在真机上永不命中，却把"未知动作"从拒绝变成了某些情况下的开/关帧。
- **单槽变量在没有并发压力时看起来够用**：一次 drain 能完成多帧，单槽会静默丢弃
  中间 id；服务器窗口因此永不满→永不放宽。凡是"每事件一份应答"的协议义务，宿主的
  数据容器必须与事件速率匹配，不能按"通常只有一帧"来定容量。
- **应答排空不能挂在渲染条件内**：ACK 的义务条件是"已呈现"，但零像素帧没有可呈现
  的矩形，渲染门控永不触发。任何"某事件必须触发动作"的链路，都要检查该动作是否被
  挂在了比事件更窄的条件上。
- **源码文本接线测试是有效的变异靶**：`test_ui.cpp` 里的 `find(...)` 断言不需要重编
  被测代码就能变红，适合锁死"调用点存在"这类无法用行为断言证明的接线。



## Batch999 原则

- **DIP 与物理像素是两个单位，混用即变形**：`ID2D1HwndRenderTarget` 的
  `HwndRenderTargetProperties` 尺寸、`DrawBitmap` 的目标矩形、`SetTransform` 全在 DIP；
  而 `GetClientRect`、`Surface`、协议坐标全在物理像素。D2D 默认取系统 DPI，
  120 DPI 下每个 DIP 变成 1.25 物理像素，画面被放大且右下被裁。必须
  `SetDpi(96,96)` 把 DIP 钉成像素，才是 1:1 契约。位图也要同 DPI，否则 D2D 会
  按 DPI 比例绘制位图，尺寸与像素数不符。
- **"DPI 已设置"不等于"渲染单位正确"**：`SetProcessDpiAwarenessContext(PER_MONITOR_AWARE_V2)`
  只让窗口拿到真实物理像素尺寸，它不会把 D2D 的 DIP 坐标变成像素。两者必须分别处理。
- **默认值最危险**：`dpiX/dpiY = 0` 表示"用系统 DPI"，看起来是"自动适配"，
  实际是把单位交给运行环境决定。凡是有 1:1 像素契约的地方，默认值必须显式覆盖。
- **设备重建路径必须重复同一设置**：`CreateDeviceResources` 会在 device loss 后重跑，
  任何只写在 `Initialize` 里的目标属性（DPI、present 选项）都会在重建时丢失。
  这类"恢复路径遗漏"是 V7 指定的高危区。


## Batch1000 原则

- **一个弹窗里混用两套绘制机制，必然出现两套配色**：Windows 系统菜单
  （`GetSystemMenu`）自带 还原/移动/大小/最小化/最大化 等原生项，用
  `COLOR_MENUTEXT`；本客户端又往里 `AppendMenuW(MF_OWNERDRAW)` 追加自绘项，
  用固定 #F5F5F5。再用 `MIM_BACKGROUND` 强制弹窗背景为 #1E1F24 后，原生项就
  变成"黑字压深底"——浅色主题机器上完全不可读。凡给容器强制了背景色，必须
  同时接管该容器内**所有**条目的前景色；不能只接管自己追加的那部分。
- **用户给的截图是最高价值的证据**：此前七轮都在读代码找根因，而"菜单颜色严重
  有问题"这个抱怨，只有截图能一眼定位到"系统菜单混绘"。凡是外观类抱怨，必须
  先要截图或自己截图，不能靠代码推理。
- **像素采样要取整行最亮值，不能取单点**：字体有抗锯齿，边缘像素亮度远低于
  字心。我第一次按固定 y 采样读到 34–78，误以为文字仍是暗色；改成"该行带内
  最亮像素"后读到 187–255，才确认修复生效。采样口径错会得出相反结论。
- **断言要落在被测系统的真实结构上**：菜单栏已有 `MFT_OWNERDRAW` 计数测试，
  但系统菜单没有；两者是不同的 HMENU。修一个容器后必须问"还有哪些同型容器"
  （V7），否则修了菜单栏漏掉标题栏右键菜单。


## Batch1001 原则

- **平台会偷偷加宽，自己再加就翻倍**：`WM_MEASUREITEM` 报的 `itemWidth` 并不是
  最终宽度——Windows 会先给它加上 `GetSystemMetrics(SM_CXMENUCHECK)`（本机 17px），
  好让勾选标记有位置。代码又自己加了 40px 边距，于是每个菜单项多出 17px，
  菜单栏两个 49px 的字之间出现 72px 空隙。凡是"我设的尺寸和显示的不一致"，
  先查平台在中间插了什么。
- **度量与绘制必须共用同一个函数**：测量里算 `sz.cx + 40`，绘制里缩进 `26`，
  两个独立常量必然漂移。抽成 `LabelInset(dpi)` 一处定义，测量和绘制都调它，
  才能保证"留出的位置"和"落笔的位置"永远一致。
- **截图缩放会伪造外观缺陷**：`screenshot` 在 2560 宽屏上按 `image_scale=0.625`
  缩放，13px 的字被压到 8px，再看图会以为"文字发虚/颜色不对"。像素测量要在
  1:1 的 `region` 截图或窗口截图上做，不能用缩放后的整屏图。
- **调试接口注入的状态变化会留下假象**：用 `/debug` 的 `resize` 改窗口尺寸后截图，
  看到"上半部 fit、下半部满宽"的两段几何，一度以为是渲染 bug；实际是旧帧残留
  叠加新尺寸的测试污染。诊断产品缺陷必须用干净启动的会话。
- **同一弹窗里混绘=两套配色**（承接 batch1000）：系统菜单由 Windows 预填原生项，
  强制背景色后必须把原生项一并改成自绘。修完要目视复验，不能只看测试。

## Batch1002 原则

- **一份状态驱动 N 个容器，角色必须是集合**：同一个视图状态同时驱动顶部菜单栏
  和标题栏系统菜单，两者各持一份 owner-draw 记录。代码用单个指针
  （zoom_label_ 等）并在装配函数里赋值，第二次装配就覆盖了第一份，
  于是只有最后装配的那份菜单跟随状态，另一份永远停在建好时的文本。
  写入方 append、更新方 for-each，才是「状态 → 多副本」的正确形状；
  单指针在结构上就只能服务一个容器，加多少断言都补不回来。
- **同一次构建里重复调用的装配函数，不得写成员指针**：BuildMenus 与
  BuildSystemMenu 都会调 AppendViewCommands。装配函数一旦持有「唯一」语义的
  成员写，它的调用次数就成了隐藏的全局假设。装配函数应当是纯追加，
  所有权交给容器。
- **Git 是中文文件的安全网，测试不是**：用 Get-Content -Raw + WriteAllText
  处理 UTF-8 中文文件会按 GBK 解码再按 UTF-8 写回，中文全变 U+FFFD。
  表现是「两个既有测试突然变红」，看起来像自己的改动引入了回归。
  识别信号是 git status 出现远超预期的行数；处置是从备份恢复并核对
  既有的中文字面量字节序列仍在。含非 ASCII 的文件只做字节级读写。
- **恢复变异后必须强制重编，否则绿证无效**：Copy-Item 保留备份的旧时间戳，
  比变异后生成的 .obj 还早，ninja 直接 "no work to do" 复用了变异体。
  判定恢复生效的依据是构建日志出现 Building，而不是没有报错。
- **勾选标记的空列是「没画」还是「画了看不见」，必须分开证**：菜单字体
  （DEFAULT_GUI_FONT = 宋体）缺 U+2713/U+2714，GDI 会退化成豆腐或空白；
  本轮实测 STOCK 与 YaHei 都缺这两个码位，而 U+221A/U+25CF/U+00D7 存在。
  所以判断勾选是否生效，必须同时看记录里的 checked 与画面上该列有无墨迹。

## Batch1003 原则

- **状态配色必须同时验证「状态差」与「前景可读」**：悬停底板与静止底板之间
  4.27:1 达标，但同一底板把 #EBEBEB 字形压到 2.82:1 —— 悬停越明显，图标越看
  不清。两个背景可区分只是必要条件，前景必须在新背景上仍然 ≥3:1。
  加任何强调色（悬停/选中/禁用）都要同时算这两组对比度。
- **断言比较两个状态时，禁止使用把它们归一化的中间变量**：测试里已有
  `rest = max(lc, lh)` / `hover = min(lc, lh)` 这种对称取值，我拿它当悬停底板去
  比字形，实际比的是静止底板，得到 12.04:1 的假绿。凡断言涉及「状态 A vs
  状态 B」，必须分别持有每个状态的原值再各自断言。
- **假绿往往长得很正常**：那次 0 失败、1030 全过，是断言自身写歪而非实现正确。
  识别方式是回读断言真正比较的两个量，而不是相信「跑通了」。
- **grep 判断常量有无使用点必须覆盖裸名**：`rtsc::ui::kCmd[A-Za-z]+` 漏掉
  using 声明引入的文件（view.cpp 里 kCmdFit/kCmdToggleSmartSizing 都是裸名）。
  判断「某标识符是否被使用」应搜标识符本身，而非带命名空间前缀的形式。
- **跨渲染系统的度量不可比**：GDI 菜单用 DEFAULT_GUI_FONT（12pt 宋体），
  标题栏由 DWM 按系统字号绘制；两者字形高度差是设计，不是缺陷。

## Batch1004 原则

- **配色审查必须逐对枚举三组对比度**：前景/静止、前景/选中、选中/静止。
  本轮只检查了前两组（都合格），漏掉「选中 vs 静止」才发现 1.22:1 ——
  状态色本身看不见。少任何一对都可能让「控件有状态但看不出状态」漏网。
- **挑状态色要按目标亮度区间反解，不能按通道差微调**：#2C2E36 比 #1E1F24
  只亮 14/255，看着像「深一点」实则在暗面板上不可辨。WCAG 用的是相对亮度比。
  正确做法是先算状态 3:1 的亮度下限与前景 4.5:1 的亮度上限，在区间内取色；
  本轮可行带仅 0.1415..0.1640，凭观感几乎不可能撞对。
- **一个色值要同时满足两组对比度时，先求可行区间再选值**：只满足状态变化会
  压垮文字，只满足文字会让状态不可见。存在交集的场景要显式求解，不要让
  两次独立调整互相破坏（batch1003 与 batch1004 是同一陷阱的两个方向）。
- **构建与测试必须分别取证**：ball.ps1 报 LNK1104 时 ctest 仍报 117/117，
  因为测试跑的是旧二进制。构建失败优先于测试结果，否则「链接被占用」
  会被误读成「构建正常」。LNK1104 走已知三步：停进程、删 exe、重建。
- **断言要读被测系统的真实配对，而不是复述期望值**：本轮测试从源码里解析
  MenuSurface/MenuHot/MenuText 三个常量再算比值，所以换任何色值都会被重新
  评估；把 3.22 这类实测值写进断言会让测试在配色改动后失去意义。

## Batch1005 原则

- **CPU 高不等于自旋**：先归因再优化。把 `kReadTimeoutMs` 2→16 后循环数降 7 倍，
  CPU 只降 1.7 倍，立刻证伪「忙轮询」假设。必须先把 CPU 分到具体函数
  （`read_ms` 是阻塞等待不计 CPU，`pump_decode_ms` 才是真 CPU），再谈改哪里。
- **「每次调用开销高」不等于「分配多」**：改复用缓冲只快 2%。要判断瓶颈是否
  在被测函数内，得写独立探针测该函数本身，再拿端到端值除单次值看放大倍数
  （本轮 615 倍 → 瓶颈在函数之外）。
- **微基准变快 ≠ 端到端变快**：解码 3.4 倍加速在端到端几乎不可见，因为该工作负载
  里解码只占整条链路一小部分。性能改动必须同时报微基准与端到端两个数；
  只报变快的那个等于自欺。
- **热路径必须按输入形态分支**：32bpp 未压缩是帧路径主力，却走「先规整再转换」
  的通用两段式，把 8.29MB 写两遍。凡通用路径出现在最热形态上，都要问能否融合成
  一趟。融合后 5.128→1.515ms。
- **性能断言要有绝对上界，不能只打印**：`median < 4.0` 让回归直接变红；
  只 printf 的基准没人看，等于没有回归防护。
- **构建与测试必须分别取证**：LNK1104 时 ctest 仍 117/117，跑的是旧二进制。
  构建非零退出优先处理，否则「链接被占用」被读成「构建正常」。

## Batch1006 原则

- **症状在客户端，根因可能在服务端**。连续几轮都在客户端加「双静默」启发式，
  却没查对端有没有能力发帧边界。先问「这个信息对方本来能给吗」，再决定要不要
  自己猜。猜出来的边界永远是时序赌注。
- **能力集是发送的前提，不是建议**。协议里每条「服务端可以发 X」都隐含
  「客户端宣告了 X」。只加发送代码不宣告能力集，对端有权丢弃；只宣告不校验
  对端回显，可能在对方不支持时发出非法 PDU。两侧都要做。
- **同一个 PDU 里有多个长度字段，必须逐个核对语义**。fast-path 一条记录里
  action/length（含自身）、update size（只含数据）、surfcmd 隐含长度三者并存，
  任一算错都越界。写长度前先读解析器的 offset 序列。
- **fast-path 与 slow-path 是两条独立封装，不能互相承载**。fast-path 不带 TPKT、
  不进 MCS Send Data；把它塞进 MCS 会让对端按 TPKT 解析失败静默丢弃。
- **否定式守卫容易把「没有加密」与「有安全层」混为一谈**。`!encrypted_` 在
  RC4 关闭加密时也为真；正确判据是正向的 `secure_`（是否走外部安全层）。
- **只数数量的断言会漏掉顺序缺陷**。帧数 >= 2 全绿，但 frameId 不递增也绿；
  必须断言序列本身（`ids[i] > ids[i-1]`），否则重放与乱序无法被发现。
- **先确认加密类型，再谈解密开销**。`--no-enhanced` 走 RC4，没有 TLS；
  把「TLS 解密」写成瓶颈是凭印象诊断。实测 TLS 21µs/PDU、RC4 93.5µs/PDU。
- **夹具的限制不是产品的缺陷**。TPKT-only 的测试夹具遇到裸 fast-path 会
  直接失败；此时要改的是测试的接入方式（换 TLS 路径），不是把产品降级去迁就夹具。
