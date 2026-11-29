# RDP 协议深度解析：从连接建立到图形渲染的完整链路

> 面向有网络协议基础的工程师。本文以 Microsoft Open Specifications 系列（[MS-RDPBCGR] 为主，辅以 [MS-RDPELE]/[MS-RDPEGFX]/[MS-RDPEDYC]/[MS-RDPRFX]/[MS-RDPERP]/[MS-RDPECLIP]/[MS-RDPEFS]/[MS-RDPEA]/[MS-RDPEUDP] 等）与 ITU-T T.123/T.124/T.125/X.224 为权威依据，逐字段、逐状态机地拆解 RDP（Remote Desktop Protocol）从 TCP 连接到屏幕像素落地的完整链路。文中所有协议字段均标注规范出处；文末给出本仓库 RTSC（mstsc 逆向重写）的实现位置作为佐证，但**规范优先于实现**。

---

## 目录

1. [协议栈总览](#1-协议栈总览)
2. [TPKT / X.224 / RDP_NEG 协商](#2-tpkt--x224--rdp_neg-协商)
3. [MCS（T.125）层](#3-mcst125层)
4. [安全层](#4-安全层)
5. [许可阶段（[MS-RDPELE]）](#5-许可阶段ms-rdpele)
6. [能力交换与 Capability Set](#6-能力交换与-capability-set)
7. [会话建立状态机 S0-S6](#7-会话建立状态机-s0-s6)
8. [Fast-Path 输入与输出](#8-fast-path-输入与输出)
9. [图形解码](#9-图形解码)
10. [绘制订单（Orders）](#10-绘制订单orders)
11. [静态虚拟通道](#11-静态虚拟通道)
12. [动态虚拟通道 drdynvc（[MS-RDPEDYC]）](#12-动态虚拟通道-drdynvcms-rdpedyc)
13. [RDPGFX：RemoteFX over DVC（[MS-RDPEGFX]）](#13-rdpgfxremotefx-over-dvcms-rdpegfx)
14. [RemoteFX 编解码（[MS-RDPRFX]）](#14-remotefx-编解码ms-rdprfx)
15. [多传输与 UDP（[MS-RDPEUDP]）](#15-多传输与-udpms-rdpeudp)
16. [RTSC 实现索引与规范对照](#16-rtsc-实现索引与规范对照)
17. [常见陷阱清单](#17-常见陷阱清单)
18. [参考规范](#18-参考规范)

---

## 1. 协议栈总览

RDP 的分层不是教科书式的七层模型，而是"承载协议 + 复用协议 + 安全协议 + 应用协议"的叠层结构。理解它的关键是：**TPKT 承载 X.224，X.224 承载 MCS，MCS 复用出 I/O 通道与若干虚拟通道，安全层横切在 MCS 之上，图形/输入/通道数据全部跑在 MCS 的 Send Data 里。**

```mermaid
flowchart TB
    subgraph App["应用层 PDU"]
        A1["Demand Active / Confirm Active"]
        A2["Graphics Update PDU (Slow-Path)"]
        A3["Fast-Path Update / Input PDU"]
        A4["Virtual Channel PDU"]
        A5["Licensing PDU"]
    end

    subgraph Sec["安全层（横切）"]
        S1["Standard RDP Security<br/>RC4 + MAC"]
        S2["Enhanced RDP Security<br/>TLS 1.0-1.3"]
        S3["CredSSP / NTLM / Kerberos"]
        S4["EUAR / Set Error Info"]
    end

    subgraph VCH["虚拟通道（MCS 复用）"]
        V1["I/O Channel 1003"]
        V2["User Channel 1007"]
        V3["静态 VC: rdpdr/cliprdr/rdpsnd"]
        V4["动态 VC: drdynvc → RDPGFX/rail/rdpusb"]
        V5["Message Channel"]
    end

    subgraph MCS["MCS（T.125）"]
        M1["Connect Initial/Response<br/>(BER)"]
        M2["Domain MCSPDU (PER aligned)<br/>Erect Domain / Attach User<br/>Channel Join / Send Data"]
    end

    subgraph X224["X.224 Class 0"]
        X1["CRQ 0xE0 / CCF 0xD0 / DR 0x80"]
        X2["Data TPDU 02 F0 80"]
    end

    subgraph TPKT["T.123"]
        T1["TPKT Header<br/>03 00 len_be16"]
    end

    TCP["TCP :3389"] --> TPKT --> X224 --> MCS --> VCH
    VCH --> App
    Sec -.横切加密/完整性.-> App
    M1 --> M2
    X1 --> X2
```

**图 1 解读**：纵向是封装关系（TCP → TPKT → X.224 → MCS → 虚拟通道 → 应用 PDU），安全层不是独立一层而是**横切**：Standard RDP Security 在 MCS 之上加 `securityHeader` + RC4；Enhanced RDP Security 用 TLS 把整条 TCP 流包起来，此时 RDP 不再有自己的 securityHeader（Client Info 与 Licensing 是例外，仍带 Basic 头）。MCS 内部又分两段：Connect Initial/Response 用 BER 编码，之后的 Domain MCSPDU 全部用 PER aligned 编码——这是实现中最容易踩坑的分界。

### 1.1 连接序列十阶段

[MS-RDPBCGR] §1.3.1.1 把连接序列划分为十个严格顺序执行的阶段：

| 序号 | 阶段 | 关键 PDU |
|---|---|---|
| 1 | Connection Initiation | X.224 CRQ/CCF + RDP_NEG |
| 2 | Basic Settings Exchange | MCS Connect Initial/Response + GCC |
| 3 | Channel Connection | Erect Domain / Attach User / Channel Join |
| 4 | RDP Security Commencement | Security Exchange PDU（仅 Standard 安全） |
| 5 | Secure Settings Exchange | Client Info PDU |
| 6 | Optional Connect-Time Auto-Detection | Auto-Detect Req/Rsp |
| 7 | **Licensing** | License Request / New License / ERROR_ALERT |
| 8 | Optional Multitransport Bootstrapping | Initiate Multitransport Req/Rsp |
| 9 | Capabilities Exchange | Demand Active / Confirm Active |
| 10 | Connection Finalization | Synchronize / Control / Persistent Key List / Font List → Font Map → Active |

> **顺序约束**（[MS-RDPBCGR] §3.3.5.3.11 / §2.2.1.13.1 / §3.3.5.3.12）：Licensing 在 Client Info 成功处理后才开始；Demand Active 在 Licensing 成功完成后才发送；服务器发完 License Error (Valid Client) 后**必须**紧接 Demand Active。

---

## 2. TPKT / X.224 / RDP_NEG 协商

### 2.1 TPKT 头（[T123] §8）

| 偏移 | 大小 | 字段 | 值 |
|---|---|---|---|
| 0 | 1 | version | `0x03` |
| 1 | 1 | reserved | `0x00` |
| 2 | 2 | length（大端） | 含 4 字节头在内的总长 |

约束：`length` 最小 7，最大 65535（u16 上限）。X.224 数据 PDU 载荷上限 65528（65535 − 4 − 3）。**TPKT 长度与实际数据不一致时 SHOULD 断链。**

### 2.2 X.224 Class 0 TPDU（[X224] §13.3/§13.4/§13.7）

公共结构 `LI(1) | code(1) | dst-ref(2) | src-ref(2) | class+options(1)` = 7 字节，LI = 其后字节数（CRQ/CCF/DR 均为 6）。

| TPDU | code | 说明 |
|---|---|---|
| Connection Request (CRQ) | `0xE0` | 客户端发起，dst-ref=0、src-ref=0、class=0 |
| Connection Confirm (CCF) | `0xD0` | 服务端响应，dst-ref=0、src-ref=0x1234、class=0 |
| Disconnect Request (DR) | `0x80` | 后随 reason(1)，LI=6 |

Data TPDU（DT，用于 MCS Send Data 的 `x224Data`）固定三字节 **`02 F0 80`**：LI=2、code=0xF0、EOT 置位（TPDU-NR=0，class 0 中恒 0）。

### 2.3 RDP Negotiation Request / Response / Failure

X.224 CRQ 的可选尾部携带 `RDP_NEG_REQ`（[MS-RDPBCGR] §2.2.1.1.1，8 字节）：

| 偏移 | 大小 | 字段 | 值 |
|---|---|---|---|
| 0 | 1 | type | `0x01` (TYPE_RDP_NEG_REQ) |
| 1 | 1 | flags | 见下 |
| 2 | 2 | length | `0x0008` |
| 4 | 4 | requestedProtocols（LE32） | 位图 |

`flags`：`0x01` RESTRICTED_ADMIN_MODE_REQUIRED、`0x02` REDIRECTED_AUTHENTICATION_MODE_REQUIRED、`0x08` CORRELATION_INFO_PRESENT。

`requestedProtocols` 位图（[MS-RDPBCGR] §2.2.1.1.1）：

| 值 | 名称 | 语义 |
|---|---|---|
| `0x00000000` | PROTOCOL_RDP | Standard RDP Security |
| `0x00000001` | PROTOCOL_SSL | TLS 1.0/1.1/1.2（5.4.5 另含 1.3） |
| `0x00000002` | PROTOCOL_HYBRID | CredSSP/NLA（SHOULD 同时置 SSL） |
| `0x00000004` | PROTOCOL_RDSTLS | RDSTLS |
| `0x00000008` | PROTOCOL_HYBRID_EX | CredSSP + Early User Auth Result |
| `0x00000010` | PROTOCOL_RDSAAD | Entra ID |

服务端在 CCF 里回 `RDP_NEG_RSP`（type=0x02）或 `RDP_NEG_FAILURE`（type=0x03）。`RDP_NEG_RSP.selectedProtocol` 是**单一位**（不是组合），且必须是客户端请求过的值；`flags` 含 `0x01` EXTENDED_CLIENT_DATA_SUPPORTED、`0x02` DYNVC_GFX_PROTOCOL_SUPPORTED、`0x08` RESTRICTED_ADMIN_MODE_SUPPORTED、`0x10` REDIRECTED_AUTHENTICATION_MODE_SUPPORTED（`0x04` 为保留位，客户端 SHOULD 忽略）。

`RDP_NEG_FAILURE.failureCode`（[MS-RDPBCGR] §2.2.1.2.2）：`0x01` SSL_REQUIRED_BY_SERVER、`0x02` SSL_NOT_ALLOWED_BY_SERVER、`0x03` SSL_CERT_NOT_ON_SERVER、`0x04` INCONSISTENT_FLAGS、`0x05` HYBRID_REQUIRED_BY_SERVER、`0x06` SSL_WITH_USER_AUTH_REQUIRED_BY_SERVER、`0x07` ENTRA_AUTH_REQUIRED_BY_SERVER。服务器发 FAILURE 后 MUST 关闭连接。

### 2.4 correlation info

当 `RDP_NEG_REQ.flags` 置 `CORRELATION_INFO_PRESENT (0x08)` 时，X.224 CRQ 在 negotiation data 之后携带 36 字节 `rdpCorrelationInfo`（[MS-RDPBCGR] §2.2.1.1.2）：

| 偏移 | 大小 | 字段 | 说明 |
|---|---|---|---|
| 0 | 1 | type | `0x01` (TYPE_RDP_CORRELATION_INFO) |
| 1 | 1 | flags | 保留，MUST 为 0 |
| 2 | 2 | length | `0x0024` (36) |
| 4 | 16 | correlationId | 16 字节关联 ID |
| 20 | 16 | reserved | 保留 |

**互斥规则**：`routingToken` 与 `cookie`（auto-reconnect）不可同时出现；`CORRELATION_INFO_PRESENT` 置位时 correlation info MUST 存在，未置位时 MUST NOT 存在。correlation info 的主要用途是让服务器把本次连接与 Sysmon/日志关联，不影响协议状态机。

> **官方字节图测试向量**（[MS-RDPBCGR] §2.2.1.2 CC 注解 dump）：
> ```
> 03 00 00 13   TPKT version=3 length=19
> 0e            X.224 LI=14
> d0            X.224 code=CC
> 00 00         dst-ref=0
> 12 34         src-ref=0x1234
> 00            class/options=0
> 02            RDP_NEG type=RSP
> 00            flags=0
> 08 00         length=8
> 00 00 00 00   selectedProtocol=PROTOCOL_RDP
> ```
> 总长 19 字节，LI=14 对应其后 14 字节（6 + 8）。

```mermaid
sequenceDiagram
    participant C as 客户端
    participant S as 服务器
    C->>S: TCP connect :3389
    C->>S: TPKT + X.224 CRQ + RDP_NEG_REQ(requestedProtocols)
    alt rdpNegData 存在
        S-->>C: TPKT + X.224 CCF + RDP_NEG_RSP(selectedProtocol)
        Note over C,S: 若 selectedProtocol 含 SSL/HYBRID → 进入 TLS
    else rdpNegData 缺失
        Note over C,S: 隐含 PROTOCOL_RDP，直接 Standard 安全
    else 服务器拒绝
        S-->>C: TPKT + X.224 CCF + RDP_NEG_FAILURE(failureCode)
        S-->>C: MUST 关闭连接
    end
```

**图 2 解读**：协商阶段只有两种合法结果——RSP（继续）或 FAILURE（断链）；rdpNegData 缺失是合法的"隐含 PROTOCOL_RDP"路径，不是错误。协商完成后，安全层在 MCS Connect Initial 之前插入（见第 4 节）。

---

## 3. MCS（T.125）层

MCS（Multipoint Communication Service，ITU-T T.125）在 RDP 里承担"复用 + 可靠传输"角色。RDP 使用 **MCS Version 2 编码规则**：Connect MCSPDU 用 **BER**（X.690 definite length），**所有后续 Domain MCSPDU 用 PER aligned**（X.691 ALIGNED BASIC-PER）。所有多字节整数字段（除 BER/PER 内部编码外）为 **little-endian**。

### 3.1 Connect Initial / Connect Response

客户端在 X.224 CCF 之后发送 `Client MCS Connect Initial PDU with GCC Conference Create Request`（[MS-RDPBCGR] §2.2.1.3），封装链共 5 层：

```
+-------------------------------------------------------------+
| TPKT Header                        4 bytes   (offset 0)     |
+-------------------------------------------------------------+
| X.224 Class 0 Data TPDU            3 bytes   (offset 4)     |
+-------------------------------------------------------------+
| MCS Connect-Initial (BER)          8+ bytes  (offset 7)     |
|   0x7F 65 | BER length | value                            |
|   value = SEQUENCE {                                        |
|       callingDomainSelector  OCTET STRING                   |
|       calledDomainSelector   OCTET STRING                   |
|       upwardFlag             BOOLEAN                        |
|       targetParameters       DomainParameters               |
|       minimumParameters      DomainParameters               |
|       maximumParameters      DomainParameters               |
|       userData               OCTET STRING  <-- GCC 层       |
|   }                                                         |
+-------------------------------------------------------------+
| GCC ConnectData (PER aligned)      variable                 |
|   t124Identifier Key | connectPDU OCTET STRING              |
+-------------------------------------------------------------+
| ConnectGCCPDU (PER aligned)        variable                 |
|   conferenceCreateRequest / conferenceCreateResponse        |
+-------------------------------------------------------------+
| RDP 用户数据块序列                  variable                 |
|   TS_UD_HEADER + payload, 反复拼接                          |
+-------------------------------------------------------------+
```

**BER 骨架逐字段**（[MS-RDPBCGR] §4.1.3 官方 dump，416 字节）：

| 字段 | BER tag | 长度 | 线上字节 |
|---|---|---|---|
| 应用标签 | `0x7F 0x65` | 2 | `7F 65` = APPLICATION 101 |
| 整体长度 | `0x82` | 3 | `82 01 94` = 404 |
| callingDomainSelector | `0x04` OCTET STRING | 3 | `04 01 01` |
| calledDomainSelector | `0x04` OCTET STRING | 3 | `04 01 01` |
| upwardFlag | `0x01` BOOLEAN | 3 | `01 01 FF` |
| targetParameters | `0x30` SEQUENCE | 27 | `30 19` + 25B |
| minimumParameters | `0x30` SEQUENCE | 27 | `30 19` + 25B |
| maximumParameters | `0x30` SEQUENCE | 30 | `30 1C` + 28B |
| userData (GCC) | `0x04` OCTET STRING | 311 | `04 82 01 33` + 307B |

**DomainParameters** 固定 8 个 INTEGER（每个 `02 <len> <value>`）：`maxChannelIds` / `maxUserIds` / `maxTokenIds` / `numPriorities` / `minThroughput` / `maxHeight` / `maxMCSPDUsize` / `protocolVersion`。客户端 SHOULD 取值（[MS-RDPBCGR] §3.2.5.3.3）：target = 34/2/0/1/0/1/65535/2，minimum = 1/1/1/1/0/1/1056/2，maximum = 65535/65535/65535/1/0/1/65535/2。服务端按 §3.3.5.3.3 的合并规则取最终值（如 `maxMCSPDUsize` 取 target 若 ∈ [124, 65528]）。

> **规范内部差异**：S23 表格规定 `maximumParameters.maxUserIds = 65535`，但 S26 的真实 Windows 客户端 dump 为 `0xFC17 = 64535`（= 65535 − 1000）。字节级回归应允许两者。

**GCC 层**（T.124 §8.7/§9.5/§9.6，PER aligned）：`ConnectData ::= SEQUENCE { t124Identifier Key, connectPDU OCTET STRING }`。`t124Identifier` 取 `object` 分支，OID `{itu-t recommendation t 124 version(0) 1}`（线上 `00 05 00 14 7C 00 01`）。`connectPDU` 是 OCTET STRING，其内容单独 PER 编码。

`ConferenceCreateRequest` 的 8 字节 PER 头 `00 08 00 10 00 01 C0 00` 是唯一一段无长度字段的纯位域，实现时应**逐字节常量填充**（[MS-RDPBCGR] §4.1.3 注解 + 本仓库重编码验证）：

| 字节 | 值 | 归属 |
|---|---|---|
| 0 | `00` | ConnectGCCPDU 头 + ConferenceCreateRequest 头（CHOICE 索引 3 位） |
| 1 | `08` | 可选位图续（userData present 在 b3）+ ConferenceName 头 |
| 2 | `00` | ConferenceName.numeric 长度决定因子（len−1=0） |
| 3 | `10` | numeric 内容（BCD 数字 `1`）+ locked/listed/conductible |
| 4 | `00` | TerminationMethod（automatic） |
| 5 | `01` | UserData SET OF size = 1 |
| 6 | `C0` | value present + Key CHOICE ext（h221NonStandard） |
| 7 | `00` | H221NonStandardIdentifier 长度−4 = 0 |

随后 4 字节 `44 75 63 61`（"Duca"）是客户端 h221 键。服务端响应侧的键是 `4D 63 44 6E`（"McDn"）。

> **PER 长度决定因子陷阱**（X.691 §10.9.3）：`n ≤ 127` 用 1 字节；`127 < n < 16384` 用 2 字节（首字节 `0x80..0xBF`）；`n ≥ 16384` 用分片形式（首字节 `0xC0..0xFF`）。`connectPDU` 长度 298 = `0x12A` ⇒ 2 字节形式 `81 2A`（高 6 位 = 1，低 8 位 = 0x2A）。写成 `82 01 2A` 是**语义错误**（会被解析成 513 + 悬挂字节）。RDP 的 Send Data 结构 MUST ≤ 16383 字节以避开分片形式。

**GCC userData 内的 RDP 数据块**（TS_UD_HEADER，4 字节）：

| 值 | 名称 | 载荷 |
|---|---|---|
| `0xC001` | CS_CORE | Client Core Data |
| `0xC002` | CS_SECURITY | Client Security Data |
| `0xC003` | CS_NET | Client Network Data |
| `0xC004` | CS_CLUSTER | Client Cluster Data |
| `0xC005` | CS_MONITOR | Client Monitor Data |
| `0xC006` | CS_MCS_MSGCHANNEL | Client Message Channel Data |
| `0xC008` | CS_MONITOR_EX | Client Monitor Extended Data |
| `0xC00A` | CS_MULTITRANSPORT | Client Multitransport Channel Data |
| `0x0C01` | SC_CORE | Server Core Data |
| `0x0C02` | SC_SECURITY | Server Security Data |
| `0x0C03` | SC_NET | Server Network Data |
| `0x0C04` | SC_MCS_MSGCHANNEL | Server Message Channel Data |

块顺序允许与图中不同（每块由 TS_UD_HEADER 标识），服务端只强制要求 CS_CORE..CS_CLUSTER 存在。`TS_UD_HEADER.length` **含本 4 字节头**。

**Client Core Data（TS_UD_CS_CORE，`0xC001`）** 关键字段：`version`（LE32，高 2 字节主版本，低 2 字节次版本；`0x00080004` = RDP 5.0–8.0，`0x00080005`..`0x00080011` = RDP 10.0–10.12）、`desktopWidth/Height`、`colorDepth`、`SASSequence`（SHOULD 为 `RNS_UD_SAS_DEL 0xAA03`）、`keyboardLayout`（HKL）、`clientBuild`、`clientName`（UTF-16LE，32 字节）、`keyboardType/SubType/FunctionKey`、`imeFileName`（UTF-16LE，64 字节）、条件可选段 `postBeta2ColorDepth` / `clientProductId` / `serialNumber` / `highColorDepth` / `supportedColorDepths` / `earlyCapabilityFlags` / `clientDigProductId` / `connectionType` / `pad1octet` / `serverSelectedProtocol` / 物理尺寸与缩放字段。

> **链式依赖**：从 `postBeta2ColorDepth` 起全部为条件可选段，且"若某字段缺失，其后所有字段 MUST NOT 出现"。块最小长度 = 4 + 128 = **132 字节**。

`earlyCapabilityFlags` 位（[MS-RDPBCGR] §2.2.1.3.2）：`0x0001` SUPPORT_ERRINFO_PDU、`0x0002` WANT_32BPP_SESSION、`0x0004` SUPPORT_STATUSINFO_PDU、`0x0008` STRONG_ASYMMETRIC_KEYS、`0x0010` RELATIVE_MOUSE_INPUT、`0x0020` VALID_CONNECTION_TYPE、`0x0040` SUPPORT_MONITOR_LAYOUT_PDU、`0x0080` SUPPORT_NETCHAR_AUTODETECT、`0x0100` SUPPORT_DYNVC_GFX_PROTOCOL、`0x0200` SUPPORT_DYNAMIC_TIME_ZONE、`0x0400` SUPPORT_HEARTBEAT_PDU、`0x0800` SUPPORT_SKIP_CHANNELJOIN。

**Server Security Data（TS_UD_SC_SEC1，`0x0C02`）**：`encryptionMethod`（`0x00` NONE / `0x01` 40BIT / `0x02` 128BIT / `0x08` 56BIT / `0x10` FIPS）、`encryptionLevel`（`0x00` NONE / `0x01` LOW / `0x02` CLIENT_COMPATIBLE / `0x03` HIGH / `0x04` FIPS）。Enhanced RDP Security 时两者 MUST 为 NONE 且 `serverRandomLen`/`serverCertLen` MUST NOT 出现。Standard 安全时跟 `serverRandom`（32 字节）与 `serverCertificate`（PROPRIETARYSERVERCERTIFICATE 或 X.509 链）。

**Server Network Data（TS_UD_SC_NET，`0x0C03`）**：`MCSChannelId`（I/O 通道号，如 1003）、`channelCount`、`channelIdArray`（与客户端请求的静态通道按位置一一对应）、可选 `Pad`（channelCount 为奇数时存在，使整块长度为 4 的倍数）。

### 3.2 Domain MCSPDU（PER aligned）

每个 Domain MCSPDU 的第一个字段是 `DomainMCSPDU` CHOICE 索引，占 **6 bit**（43 个备选，range=43 → X.691 §10.5.7.1 的 "33 to 64 → 6 bits"），随后按 ALIGNED 规则补齐到字节边界。

| 索引 | 6-bit | 首字节 | 备选 |
|---|---|---|---|
| 1 | `000001` | `0x04` | erectDomainRequest |
| 8 | `001000` | `0x21` | disconnectProviderUltimatum |
| 10 | `001010` | `0x28` | attachUserRequest |
| 11 | `001011` | `0x2E` | attachUserConfirm |
| 14 | `001110` | `0x38` | channelJoinRequest |
| 15 | `001111` | `0x3E` | channelJoinConfirm |
| 25 | `011001` | `0x64` | sendDataRequest |
| 26 | `011010` | `0x68` | sendDataIndication |

**编码规则要点**（X.691）：
- `UserId = DynamicChannelId = INTEGER (1001..65535)`，range=64535 → 两字节整数字段，**线上值 = userId − 1001**（例：1007 → `00 06`）。
- `ChannelId = INTEGER (0..65535)`，range=65536 → 两字节整数字段，**线上值就是原值**（例：1003 → `03 EB`）。
- `Result` ENUMERATED（16 值 → 4 bit）、`Reason`（5 值 → 3 bit）、`DataPriority`（4 值 → 2 bit）。
- `segmentation` 是 `BIT STRING SIZE(2)`，2 bit，索引 0 先传（begin=0x02，end=0x01）。

#### Erect Domain Request

```
03 00 00 0c 02 f0 80 04 01 00 01 00
```
`mcsEDrq` 5 字节：索引 1 + 填充（`0x04`）+ `subHeight` 长度决定因子 `01` + 值 `00` + `subInterval` 长度决定因子 `01` + 值 `00`。客户端 SHOULD 两者都置 0。

#### Attach User Request / Confirm

```
Request:  03 00 00 08 02 f0 80 28
Confirm:  03 00 00 0b 02 f0 80 2e 00 00 06
```
`AttachUserConfirm` 的 `0x2E` = 索引 11 + `initiator` present 位 + `result` 4 bit 起始。`result = rt-successful(0)` 时 `initiator` MUST 存在（即 User Channel ID）；`result = rt-unspecified-failure(14)` 时 SHOULD NOT 存在。**RDP 服务端只用 0 与 14 两个值。**

#### Channel Join Request / Confirm

```
Request (1007):  03 00 00 0c 02 f0 80 38 00 06 03 ef
Confirm (1007):  03 00 00 0f 02 f0 80 3e 00 00 06 03 ef 03 ef
```
`ChannelJoinConfirm` 的 `0x3E` = 索引 15 + `channelId` present 位 + `result` 4 bit。成功时 `channelId` MUST 存在且必须等于请求里的 `channelId`。

**加入顺序**（[MS-RDPBCGR] §3.2.5.3.8，顺序发送）：
1. User Channel（id 来自 Attach User Confirm 的 initiator）
2. I/O Channel（id 来自 Server Network Data 的 MCSChannelId）
3. Message Channel（仅当 Server Message Channel Data 的 MCSChannelID 非 0）
4. Static Virtual Channels（id 来自 channelIdArray，与请求顺序一一对应）

例外：RDP 8.1/10.x 客户端可批量一次性发送；若双方都支持 `SKIP_CHANNELJOIN` 则可完全跳过。

#### Send Data Request / Indication

```
SDrq 头: 64 00 06 03 eb 70 50 ...
```
`0x64` = 索引 25 + 填充；`initiator` = `00 06`（1007）；`channelId` = `03 EB`（1003）；`0x70` = `dataPriority(01) | segmentation(11) | padding(0000)`；`0x50` = userData 长度决定因子（80）。`SendDataIndication` 同理，首字节 `0x68`（索引 26），`initiator` 固定为 Server Channel `0x03EA`（1002）。

#### Disconnect Provider Ultimatum（DPUM）

索引 8，`0x21` = 索引 8 + `reason` 前 2 位。用于连接异常终止。

```mermaid
sequenceDiagram
    participant C as 客户端
    participant S as 服务器
    C->>S: X.224 CRQ + RDP_NEG_REQ
    S-->>C: X.224 CCF + RDP_NEG_RSP
    Note over C,S: (TLS / CredSSP 在此插入，见第 4 节)
    C->>S: MCS Connect Initial (BER) + GCC CCrq
    S-->>C: MCS Connect Response (BER) + GCC CCrsp
    C->>S: Erect Domain Request (0x04)
    C->>S: Attach User Request (0x28)
    S-->>C: Attach User Confirm (0x2E, initiator=1007)
    C->>S: Channel Join Req: User(1007)
    S-->>C: Channel Join Cfm: User
    C->>S: Channel Join Req: I/O(1003)
    S-->>C: Channel Join Cfm: I/O
    C->>S: Channel Join Req: rdpdr(1004) / cliprdr(1005) / rdpsnd(1006)
    S-->>C: Channel Join Cfm: 各通道
    Note over C,S: 之后所有 RDP PDU 走 Send Data (SDrq/SDin)
```

**图 3 解读**：MCS 连接建立是一条严格的请求-确认链。Channel Join 必须**串行**发送（前一个 Confirm 到达后才发下一个），除非双方协商跳过。所有通道加入完成后，RDP 才进入安全/许可/能力交换阶段，此时 PDU 全部走 `mcsSDrq`/`mcsSDin` 封装。

---

## 4. 安全层

RDP 有两套安全模型：**Standard RDP Security**（RC4 + 自签名证书，[MS-RDPBCGR] §5.3）与 **Enhanced RDP Security**（TLS 或 CredSSP，[MS-RDPBCGR] §5.4）。两者互斥，由 X.224 协商阶段的 `selectedProtocol` 决定。

### 4.1 Standard RDP Security（RC4 + 密钥派生 + MAC）

Standard 安全使用服务器自签名证书（PROPRIETARYSERVERCERTIFICATE）里的 RSA 公钥加密一个"premaster secret"，双方各自派生出会话密钥，之后用 RC4 加密 + MAC 做完整性。

**密钥派生链**（[MS-RDPBCGR] §5.3.4/§5.3.5）：

```
clientRandom[32] ──RSA 加密──> Security Exchange PDU ──> 服务器
serverRandom[32] ──明文（Server Security Data）──> 客户端

PreMasterSecret = Random[48]  (客户端生成)
MasterSecret    = MD5(PreMasterSecret + clientRandom + serverRandom)[48]
SessionKeyBlob  = MD5(MasterSecret + clientRandom + serverRandom)[48]
                 ├─ MACKey128[16]  (RC4 HMAC 密钥)
                 ├─ FinalKey128[16] (RC4 加密密钥)
                 └─ ...
```

> **实现要点**：`clientRandom` 用 RSA 公钥加密后放进 `TS_SECURITY_PACKET`（Security Exchange PDU，[MS-RDPBCGR] §2.2.1.10）。RSA blob 格式是 `magic("RSA1") / keylen / bitlen / datalen / pubExp / modulus`，**不是** CryptoAPI 的 `PUBLICKEYBLOB` 内存布局（无 `bType/bVersion/aiKeyAlg`），且 modulus 尾部强制 8 字节零填充。

**MAC 生成**（Non-FIPS，[MS-RDPBCGR] §5.3.6.1）：

```
Pad1 = 0x36 × 40
Pad2 = 0x5C × 48
SHAComponent = SHA(MACKeyN + Pad1 + DataLength + Data)
MACSignature = First64Bits(MD5(MACKeyN + Pad2 + SHAComponent))
```

若 `SEC_SECURE_CHECKSUM (0x0800)` 置位，则用 **salted MAC**（[MS-RDPBCGR] §5.3.6.1.1），把 `salt` 混进 SHA/MD5 输入。

**Security Header**（[MS-RDPBCGR] §2.2.8.1.1.2.x）：

| 头 | 大小 | 使用条件 |
|---|---|---|
| Basic（TS_SECURITY_HEADER） | 4 字节 | Encryption Level = LOW(1) |
| Non-FIPS（TS_SECURITY_HEADER1） | 12 字节 | Method ∈ {40BIT, 56BIT, 128BIT} |
| FIPS（TS_SECURITY_HEADER2） | 16 字节 | Method = FIPS |

Basic 头只有 `flags(2) + flagsHi(2)`；Non-FIPS 在 Basic 后加 8 字节 `dataSignature`（MAC）。`flags` 关键位：`SEC_EXCHANGE_PKT 0x0001`、`SEC_ENCRYPT 0x0008`、`SEC_INFO_PKT 0x0040`、`SEC_LICENSE_PKT 0x0080`、`SEC_SECURE_CHECKSUM 0x0800`、`SEC_FLAGSHI_VALID 0x8000`。

### 4.2 Enhanced RDP Security：TLS（SChannel）

TLS 是 Enhanced RDP Security 的**子集**（[MS-RDPBCGR] §5.4.5.1）：

- 允许 TLS 1.0/1.1/1.2/1.3，由 `PROTOCOL_SSL (0x00000001)` 表示。
- **密码套件规范未规定**，完全交给 TLS 实现；实测目标服务器默认协商到 `AES256-GCM-SHA384`（TLS 1.2）或 `TLS_AES_256_GCM_SHA384`（TLS 1.3）。
- 证书校验**不要求**共享可信 CA 根（[MS-CSSP] §3.1.5 step 1）；服务器 SHOULD 用公共 CA 签发**或**自签名证书。
- **不支持 TLS 会话恢复**。
- 服务器**不请求**客户端证书。
- SNI/ALPN 规范均未提及；实测带不带 SNI 都握手成功，服务器不协商 ALPN。

**TLS 握手插入位置**（[MS-RDPBCGR] §3.2.5.3.2）：X.224 CCF 之后、MCS Connect Initial 之前。握手完成后，**从 MCS Connect Initial 起所有 TPKT 帧原样放进 TLS application data**，不再有 Standard RDP Security 的 securityHeader。一个 TLS record 可装多个 TPKT 帧，一个 TPKT 帧也可跨多个 TLS record——必须按 TPKT 长度字段重新组帧。

> **实现要求**（[MS-RDPBCGR] Appendix A `<57>`）：Microsoft RDP 5.2–10.5 服务器要求客户端把 `ClientKeyExchange`、`ChangeCipherSpec`、`Finished` 三条消息**合并到同一帧**发送。

### 4.3 CredSSP / NTLM（NLA）

CredSSP（[MS-CSSP]）在 TLS 之上运行，用于网络级认证（NLA）。`PROTOCOL_HYBRID (0x02)` 与 `PROTOCOL_HYBRID_EX (0x08)` 都走 CredSSP，后者额外在握手完成后发 **Early User Authorization Result PDU (EUAR)**。

**TSRequest ASN.1**（[MS-CSSP] §2.2.1）：

```asn1
TSRequest ::= SEQUENCE {
        version    [0] INTEGER,
        negoTokens [1] NegoData  OPTIONAL,
        authInfo   [2] OCTET STRING OPTIONAL,
        pubKeyAuth [3] OCTET STRING OPTIONAL,
        errorCode  [4] INTEGER OPTIONAL,
        clientNonce [5] OCTET STRING OPTIONAL
}
```

**五步状态机**（[MS-CSSP] §3.1.5）：

| 步 | 方向 | 字段 | 说明 |
|---|---|---|---|
| 0 | — | — | 先完成 TLS 握手 |
| 1 | client→server | version + negoTokens(NTLM NEGOTIATE) | 发起 SPNEGO/NTLM |
| 2 | server→client | version + negoTokens(NTLM CHALLENGE) | 回 challenge |
| 3 | client→server | version + negoTokens(NTLM AUTHENTICATE) + pubKeyAuth (+ clientNonce if v≥5) | 最后一个 SPNEGO token 时 MUST 同时填 negoTokens 与 pubKeyAuth |
| 4 | server→client | version + pubKeyAuth | 回公钥绑定 |
| 5 | client→server | version + authInfo | 发凭据（TSCredentials） |

**pubKeyAuth 算法随版本分叉**（[MS-CSSP] §3.1.5 / §5.1）：
- **v2/3/4**：加密 ASN.1 编码的 `SubjectPublicKeyInfo.subjectPublicKey` 原文。
- **v5/6**：加密 `SHA-256(CredSSP Client-To-Server Binding Hash + NUL + clientNonce + SubjectPublicKey)`，即 SHA-256 绑定哈希。

这是 CredSSP 最容易实现错的地方。`clientNonce` 是 32 字节密码学随机数，仅 v≥5 使用。

**NTLM 侧**（[MS-NLMP]）：`NEGOTIATE_MESSAGE` / `CHALLENGE_MESSAGE` / `AUTHENTICATE_MESSAGE` 三段式。客户端 MUST 自己补 `MsvAvTargetName (0x0009)` 与 `MsvAvChannelBindings (0x000A)` 两个 AV_PAIR（服务器不下发）。`NTLMSSP_MESSAGE_SIGNATURE` 用于消息完整性，`KXKEY`/`SIGNKEY`/`SEALKEY` 派生见 [MS-NLMP] §3.4.5。

**EUAR PDU**（[MS-RDPBCGR] §2.2.10.2）：仅当客户端请求 `PROTOCOL_HYBRID_EX` 时发送，**4 字节裸 PDU**（无 TPKT/X.224/MCS 头），字段 `authorizationResult`（`0x00000000` AUTHZ_SUCCESS / `0x00000005` AUTHZ_ACCESS_DENIED）。客户端收到 ACCESS_DENIED SHOULD 断链。

```mermaid
sequenceDiagram
    participant C as 客户端
    participant S as 服务器
    C->>S: RDP_NEG_REQ(requestedProtocols=0x0B)
    S-->>C: RDP_NEG_RSP(selectedProtocol=0x08)
    rect rgb(230,240,255)
    Note over C,S: TLS 握手（record 层）
    C->>S: ClientHello
    S-->>C: ServerHello / Certificate / Done
    C->>S: ClientKeyExchange + CCS + Finished（同一帧）
    S-->>C: CCS + Finished
    end
    rect rgb(255,240,230)
    Note over C,S: CredSSP（TLS 内）
    C->>S: TSRequest(v6, NTLM NEGOTIATE)
    S-->>C: TSRequest(v6, NTLM CHALLENGE)
    C->>S: TSRequest(v6, NTLM AUTHENTICATE + pubKeyAuth)
    S-->>C: TSRequest(v6, pubKeyAuth)
    C->>S: TSRequest(v6, authInfo=TSCredentials)
    end
    S-->>C: EUAR (4B, 0x00000000)
    C->>S: MCS Connect Initial（TLS 内）
```

**图 4 解读**：安全层是"双层嵌套"：TLS 先把 TCP 流变成加密通道，CredSSP 再在 TLS 内做用户认证。EUAR 是 HYBRID_EX 独有的"提前授权结果"，位于 CredSSP 完成之后、MCS Connect Initial 之前，是裸 4 字节 PDU，读取器必须在该窗口切换到"读 4 字节"模式。

---

## 5. 许可阶段（[MS-RDPELE]）

许可阶段（Licensing）在 Client Info PDU 成功处理后开始，在 Demand Active PDU 之前结束。它的目标是"把服务器持有的 CAL（Client Access License）发给客户端"。

### 5.1 传输封装（5 层）

```
+--------------------------------------------------------------+
| TPKT Header                     4 bytes   ([T123] §8)        |
+--------------------------------------------------------------+
| X.224 Class 0 Data TPDU         3 bytes   ([X224] §13.7)     |
+--------------------------------------------------------------+
| MCS Send Data Request/Indication (PER)   variable ([T125])   |
+--------------------------------------------------------------+
| securityHeader                  variable  ([MS-RDPBCGR]      |
|   Basic 4B / Non-FIPS 12B / FIPS 16B                         |
|   标志位 MUST 含 SEC_LICENSE_PKT (0x0080)                    |
+--------------------------------------------------------------+
| preamble (LICENSE_PREAMBLE)     4 bytes                      |
+--------------------------------------------------------------+
| LicensingMessage                variable                     |
+--------------------------------------------------------------+
```

> **例外**：许可 PDU **始终**带 security header（RDP 的两个例外之一，另一个是 Client Info PDU）。`flags` MUST 含 `SEC_LICENSE_PKT (0x0080)`。

### 5.2 LICENSE_PREAMBLE（4 字节）

| 偏移 | 长度 | 字段 | 说明 |
|---|---|---|---|
| 0 | 1 | `bMsgType` | 许可消息类型 |
| 1 | 1 | `flags` | 低 4 bit = 协议版本（0x2/0x3），bit7 = EXTENDED_ERROR_MSG_SUPPORTED |
| 2 | 2 | `wMsgSize` | 整个许可包长度（含 4 字节 preamble） |

> **命名陷阱**：同一字节在 [MS-RDPBCGR] 叫 `flags`，在 [MS-RDPELE] 注解里叫 `bVersion`。实现按 `flags` 处理，发送时构造 `0x03 | 0x80 = 0x83`。

### 5.3 全部许可消息类型（8 个值）

| 值 | 名称 | 方向 | 载荷 |
|---|---|---|---|
| `0x01` | LICENSE_REQUEST | server→client | SERVER_LICENSE_REQUEST |
| `0x02` | PLATFORM_CHALLENGE | server→client | SERVER_PLATFORM_CHALLENGE |
| `0x03` | NEW_LICENSE | server→client | SERVER_NEW_LICENSE |
| `0x04` | UPGRADE_LICENSE | server→client | SERVER_UPGRADE_LICENSE |
| `0x12` | LICENSE_INFO | client→server | CLIENT_LICENSE_INFO |
| `0x13` | NEW_LICENSE_REQUEST | client→server | CLIENT_NEW_LICENSE_REQUEST |
| `0x15` | PLATFORM_CHALLENGE_RESPONSE | client→server | CLIENT_PLATFORM_CHALLENGE_RESPONSE |
| `0xFF` | ERROR_ALERT | 双向 | LICENSE_ERROR_MESSAGE |

> **枚举边界**：不是连续区间，MUST 用白名单匹配。`ERROR_ALERT` 用 `0xFF` 而非 `0x05`。**不存在** `LICENSE_REQUEST_FAILED` 消息类型。

### 5.4 关键消息结构

**SERVER_LICENSE_REQUEST (0x01)**：`ServerRandom[32]` + `ProductInfo` + `KeyExchangeList`（BB_KEY_EXCHG_ALG_BLOB 0x000D）+ `ServerCertificate`（BB_CERTIFICATE_BLOB 0x0003）+ `ScopeList`。

**CLIENT_NEW_LICENSE_REQUEST (0x13)**：`PreferredKeyExchangeAlg`（MUST = 1 RSA）+ `PlatformId` + `ClientRandom[32]` + `EncryptedPreMasterSecret`（BB_RANDOM_BLOB 0x0002，RSA 加密的 48 字节 premaster）+ `ClientUserName` + `ClientMachineName`。

**SERVER_PLATFORM_CHALLENGE (0x02)**：`ConnectFlags`（保留，MUST 忽略）+ `EncryptedPlatformChallenge`（RC4 加密）+ `MACData[16]`。

**CLIENT_PLATFORM_CHALLENGE_RESPONSE (0x15)**：`EncryptedPlatformChallengeResponse`（BB_ENCRYPTED_DATA_BLOB 0x0009）+ `EncryptedHWID`（0x0009）+ `MACData[16]`。

**SERVER_NEW_LICENSE (0x03) / SERVER_UPGRADE_LICENSE (0x04)**：字节结构完全一致，仅 `bMsgType` 不同。`EncryptedLicenseInfo`（BB_ENCRYPTED_DATA_BLOB）+ `MACData[16]`。

**LICENSE_ERROR_MESSAGE (0xFF)**：`dwErrorCode` + `dwStateTransition` + `bbErrorInfo`（BB_ERROR_BLOB 0x0004）。

关键错误码：`ERR_INVALID_SERVER_CERTIFICATE 0x01`、`ERR_NO_LICENSE 0x02`、`ERR_INVALID_MAC 0x03`、`ERR_INVALID_SCOPE 0x04`、`ERR_NO_LICENSE_SERVER 0x06`、**`STATUS_VALID_CLIENT 0x07`（成功）**、`ERR_INVALID_CLIENT 0x08`、`ERR_INVALID_PRODUCTID 0x0B`、`ERR_INVALID_MESSAGE_LEN 0x0C`。

状态迁移码：`ST_TOTAL_ABORT 0x01`、**`ST_NO_TRANSITION 0x02`（成功）**、`ST_RESET_PHASE_TO_START 0x03`、`ST_RESEND_LAST_MESSAGE 0x04`。

> **最重要的语义**：`ERROR_ALERT` **不一定是失败**。`dwErrorCode = STATUS_VALID_CLIENT (0x07)` + `dwStateTransition = ST_NO_TRANSITION (0x02)` 表示"许可阶段成功结束，客户端无需许可证"，这就是 [MS-RDPBCGR] 里单独命名的 **Server License Error PDU - Valid Client**。服务器在 personal terminal server 或客户端已持有有效 CAL 时直接发这条 PDU，客户端**必须**当成功处理。

### 5.5 许可 PDU 序列

```mermaid
sequenceDiagram
    participant C as 客户端
    participant S as 服务器
    Note over C,S: Client Info PDU 成功处理之后
    S-->>C: 0x01 LICENSE_REQUEST
    alt 本地有匹配 CAL
        C-->>S: 0x12 LICENSE_INFO
        alt CAL 有效且无需升级
            S-->>C: 0xFF ERROR_ALERT(0x07, 0x02) ← 成功结束
        else CAL 需升级
            S-->>C: 0x02 PLATFORM_CHALLENGE
            C-->>S: 0x15 PLATFORM_CHALLENGE_RESPONSE
            S-->>C: 0x04 UPGRADE_LICENSE
        end
    else 本地无 CAL
        C-->>S: 0x13 NEW_LICENSE_REQUEST
        S-->>C: 0x02 PLATFORM_CHALLENGE
        C-->>S: 0x15 PLATFORM_CHALLENGE_RESPONSE
        S-->>C: 0x03 NEW_LICENSE
    else 客户端放弃
        C-->>S: 0xFF ERROR_ALERT(ERR_NO_LICENSE)
    end
    S-->>C: Demand Active PDU（许可阶段完成后）
```

**图 5 解读**：许可阶段是一个分支状态机。服务器先发 LICENSE_REQUEST；客户端根据本地 license store 有无 CAL 走三条合法分支（LICENSE_INFO / NEW_LICENSE_REQUEST / ERROR_ALERT(ERR_NO_LICENSE)）；之后可能进入 Platform Challenge 往返；最终以 ERROR_ALERT(0x07, 0x02) 或 NEW_LICENSE/UPGRADE_LICENSE 结束。**ERROR_ALERT(0x07, 0x02) 是成功信号**，不是失败——这是实现中最常见的误解。

---

## 6. 能力交换与 Capability Set

许可阶段结束后，服务器发送 **Server Demand Active PDU**（[MS-RDPBCGR] §2.2.1.13.1），客户端回 **Client Confirm Active PDU**（§2.2.1.13.2）。两者都携带一个能力集列表，宣告各自支持的功能。

### 6.1 共享 PDU 头

**TS_SHARECONTROLHEADER**（6 字节，[MS-RDPBCGR] §2.2.8.1.1.1.1）：

| 偏移 | 长度 | 字段 | 说明 |
|---|---|---|---|
| 0 | 2 | `totalLength` | 含本 6 字节头在内的包总长 |
| 2 | 2 | `pduType` | 位域：低 4 bit = type，高 12 bit = PDUVersion（MUST = 0x1） |
| 4 | 2 | `pduSource` | 发送该 PDU 的 MCS 通道 ID |

`pduType` 编码等价式：`pduType = (PDUVersion << 4) | type`。

| type | 名称 | PDU |
|---|---|---|
| 0x1 | PDUTYPE_DEMANDACTIVEPDU | Demand Active |
| 0x3 | PDUTYPE_CONFIRMACTIVEPDU | Confirm Active |
| 0x6 | PDUTYPE_DEACTIVATEALLPDU | Deactivate All |
| 0x7 | PDUTYPE_DATAPDU | Data PDU（实际类型由 pduType2 决定） |
| 0xA | PDUTYPE_SERVER_REDIR_PKT | Server Redirection |

**TS_SHAREDATAHEADER**（18 字节，[MS-RDPBCGR] §2.2.8.1.1.1.2）：`shareControlHeader` + `shareID` + `pad1` + `streamID` + `uncompressedLength` + `pduType2` + `compressedType` + `compressedLength`。

`streamID`：`0x00` UNDEFINED（仅 Server Synchronize 可因 bug 使用）、`0x01` LOW、`0x02` MED、`0x04` HI。

`pduType2` 关键值：`0x02` UPDATE、`0x14` CONTROL、`0x1B` POINTER、`0x1C` INPUT、`0x1F` SYNCHRONIZE、`0x27` FONTLIST、`0x28` FONTMAP、`0x2B` BITMAPCACHE_PERSISTENT_LIST、`0x37` MONITOR_LAYOUT_PDU。

`compressedType`：低 4 bit 压缩包类型（`0x0` 8K、`0x1` 64K、`0x2` RDP6、`0x3` RDP61），`0x20` PACKET_COMPRESSED、`0x40` PACKET_AT_FRONT、`0x80` PACKET_FLUSHED。

### 6.2 Demand Active / Confirm Active

**TS_DEMAND_ACTIVE_PDU**（[MS-RDPBCGR] §2.2.1.13.1.1）：`shareID` + `lengthSourceDescriptor` + `lengthCombinedCapabilities` + `sourceDescriptor` + `numberCapabilities` + `pad2Octets` + `capabilitySets`。

**TS_CAPS_SET**（4 字节头 + 载荷）：`capabilitySetType`（LE16）+ `lengthCapability`（LE16，**含本 4 字节头**）。

> **长度口径**：`lengthCombinedCapabilities` = `numberCapabilities` + `pad2Octets` + `capabilitySets` 之和；`lengthCapability` 含 4 字节头。三个长度字段（totalLength、lengthCombinedCapabilities、sum(lengthCapability)）在规范上独立，实现必须做边界校验。

### 6.3 Capability Set 类型表

| 值 | 名称 | 说明 |
|---|---|---|
| 0x0001 | General | 协议版本、常规标志 |
| 0x0002 | Bitmap | 位图能力（色深、压缩标志） |
| 0x0003 | Order | 支持的绘制订单（MemBlt/Mem3Blt 等） |
| 0x0004 | Bitmap Cache Rev1 | 旧版位图缓存 |
| 0x0005 | Control | 控制能力 |
| 0x0007 | Activation | 窗口激活 |
| 0x0008 | Pointer | 指针能力 |
| 0x0009 | Share | 共享能力 |
| 0x000A | Color Cache | 颜色缓存 |
| 0x000C | Sound | 声音 |
| 0x000D | Input | 输入能力（键盘/鼠标/Unicode/相对） |
| 0x000E | Font | 字体 |
| 0x000F | Brush | 画笔 |
| 0x0010 | Glyph Cache | 字形缓存 |
| 0x0011 | Offscreen Cache | 离屏缓存 |
| 0x0012 | Bitmap Cache Host Support | 主机缓存支持 |
| 0x0013 | Bitmap Cache Rev2 | Rev2 缓存（持久键） |
| 0x0014 | Virtual Channel | 虚拟通道分片/压缩 |
| 0x0015 | Draw NineGrid Cache | DrawNineGrid 缓存 |
| 0x0016 | Draw GDI+ | GDI+ 缓存 |
| 0x0017 | RAIL | RemoteApp |
| 0x0018 | Window | 窗口列表 |
| 0x0019 | CompDesk | 桌面合成 |
| 0x001A | Multifragment Update | 多分片更新（maxUncompressedSize） |
| 0x001B | Large Pointer | 大指针 |
| 0x001C | Surface Commands | Surface 命令（RemoteFX 承载） |
| 0x001D | Bitmap Codecs | 位图编解码器（NSCodec/RemoteFX/ClearCodec/Progressive） |
| 0x001E | Frame Acknowledge | 帧确认（QoE） |

> **空洞**：`0x0006` 与 `0x000B` 在 0x0001..0x001E 范围内是空洞，未分配。

**关键 Capability Set 细节**：

- **General Capability Set**：`osMajorType`（`0x0001` OSMAJORTYPE_WINDOWS）、`osMinorType`（`0x0003` OSMINORTYPE_WINDOWS_NT）、`protocolVersion`（MUST = `TS_CAPS_PROTOCOLVERSION 0x0200`）、`pad2octetsA`、`compressionTypes`（MUST = 0）、`extraFlags`（`0x0001` FASTPATH_OUTPUT_SUPPORTED、`0x0004` LONG_CREDENTIALS_SUPPORTED、`0x0008` AUTORECONNECT_SUPPORTED、`0x0010` ENC_SALTED_CHECKSUM、`0x0400` NO_BITMAP_COMPRESSION_HDR）、`updateCapabilityFlag`、`remoteUnshareFlag`、`compressionLevel`、`refreshRectSupport`、`suppressOutputSupport`。
- **Bitmap Capability Set**：`preferredBitsPerPixel`、`receive1BitPerPixel`..`receive32BitsPerPixel`、`desktopWidth/Height`、`desktopResizeFlag`、`bitmapCompressionFlag`（`0x0001` 支持压缩，**32bpp 时必须置位**）、`highColorDepth`、`drawingFlags`（`0x01` ALLOW_CACHE_WAITING_LIST、`0x02` ALLOW_DYNAMIC_COLOR_FIDELITY 等）。
- **Order Capability Set**：`orderSupport[32]` 字节数组（每个订单一个布尔）、`terminalDescriptor`、`extraFlags`（`0x0001` NEGOTIATE_ORDER_SUPPORT、`0x0004` ZERO_BOUNDS_DELTAS_SUPPORT）、`textFlags`、`orderExFlags`、`supportedOrders` 位图（`TS_ORDER_FLAG_MEMBLT` 等）。
- **Input Capability Set**：`inputFlags`（`0x0001` INPUT_FLAG_SCANCODE、`0x0002` INPUT_FLAG_MOUSE、`0x0004` INPUT_FLAG_MOUSEX、`0x0008` INPUT_FLAG_FASTPATH_INPUT、`0x0010` INPUT_FLAG_UNICODE、`0x0020` INPUT_FLAG_FASTPATH_INPUT2、`0x0040` INPUT_FLAG_UNUSED1、`0x0080` INPUT_FLAG_RELMOUSE）、`pad2Octets`、`keyboardLayout`、`keyboardType`、`keyboardSubType`、`keyboardFunctionKey`、`imeFileName`。
- **Virtual Channel Capability Set**：`flags`（`0x0001` VCCAPS_COMPR_SC、`0x0002` VCCAPS_COMPR_CS_8K、`0x0004` VCCAPS_NO_COMPRESSION）、`VCChunkSize`（MCS Send Data 分片大小，0 表示不分片）。
- **Multifragment Update Capability Set**：`MaxUncompressedSize`（单个 Update PDU 最大未压缩长度），让客户端告诉服务器"我可以一次收多大的更新"。
- **Bitmap Codecs Capability Set**：`codecCount` + 若干 `TS_BITMAPCODEC`（`codecGUID` + `codecId` + `codecPropertiesLength` + `codecProperties`）。GUID 如 `CODEC_GUID_NSCODEC`（NSCodec）、`CODEC_GUID_REMOTEFX`、`CODEC_GUID_CLEARCODEC`。
- **Frame Acknowledge Capability Set**：`frameAcknowledgeType`（`0x0001` 支持 FRAME_ACKNOWLEDGE），用于 QoE 帧确认。

### 6.4 能力交换的语义

能力交换是**双向宣告**，不是协商：服务器在 Demand Active 里宣告"我支持这些"，客户端在 Confirm Active 里宣告"我支持这些"。**双方按交集工作**。服务器不会因客户端缺某个能力而拒绝连接，只会退回低带宽路径。

> **实现陷阱**：`TS_BITMAPCODEC.codecGUID` 是 GUID（16 字节），但 [MS-RDPBCGR] 的位域图把它画成 `0 | 1 | ... | 15` 的字节序列。解码时必须按 GUID 的 little-endian 规则（前 3 个字段 LE，后 2 个字段大端）读取，不能按普通字节数组。

---

## 7. 会话建立状态机 S0-S6

从 Capability Exchange 到 Active 阶段，RDP 定义了一个明确的状态机（[MS-RDPBCGR] §1.3.1.3 / §3.2.5.3.13 / §3.2.5.3.14）：

| 状态 | 名称 | 入口条件 | 出口动作 |
|---|---|---|---|
| S0 | Deactivate All | 收到 Deactivate All PDU | 清所有 surface/cache，准备重协商 |
| S1 | Demand Active（服务器） | 许可完成 | 服务器发 Demand Active |
| S2 | Confirm Active（客户端） | 收到 Demand Active | 客户端回 Confirm Active |
| S3 | Synchronize | 收到 Confirm Active | 客户端发 Client Synchronize |
| S4 | Control Cooperate | — | 客户端发 Control Cooperate |
| S5 | Request Control | — | 客户端发 Control Request Control |
| S6 | Font List → Font Map | — | 客户端发 Font List，服务器回 Font Map |
| Active | 激活 | 收到 Font Map | 进入图形/输入正常交互 |

```mermaid
stateDiagram-v2
    [*] --> S0: Deactivate All PDU
    S0 --> S1: 服务器发 Demand Active
    S1 --> S2: 客户端回 Confirm Active
    S2 --> S3: 客户端发 Client Synchronize
    S3 --> S4: 客户端发 Control Cooperate
    S4 --> S5: 客户端发 Control Request Control
    S5 --> S6: 客户端发 Font List
    S6 --> Active: 服务器回 Font Map
    Active --> Active: 图形/输入正常交互
    Active --> S0: Deactivate All（重连/降级）
    S5 --> S5: 服务器回 Granted Control
```

**图 6 解读**：状态机是严格的单向链。S3-S5 是"最终化"（Finalization）阶段：Synchronize 让双方对齐消息序列号；Control Cooperate/Request Control 协商远程控制权限；Font List/Font Map 交换字体映射表。收到 Font Map 后才进入 Active，此时图形更新与输入事件才开始流动。

**Finalization PDU 细节**（[MS-RDPBCGR] §2.2.1.14/§2.2.1.15/§2.2.1.16/§2.2.1.17/§2.2.1.18/§2.2.1.22）：

- **Client Synchronize PDU**（`pduType2 = 0x1F`）：`messageType`（MUST = 0x0001）+ `targetUser`（MUST = 0x03EA = 1002 Server Channel）。
- **Client Control PDU**（`pduType2 = 0x14`）：`action`（`0x0001` Request Control / `0x0002` Granted Control / `0x0003` Detach / `0x0004` Cooperate）+ `grantId` + `controlId`。`grantId`/`controlId` MUST 被忽略（服务器在 Granted Control 里发非零值）。
- **Client Font List PDU**（`pduType2 = 0x27`）：`numberFonts` + `totalSize` + `listFlags` + `entrySize`。
- **Server Font Map PDU**（`pduType2 = 0x28`）：`numberEntries` + `totalSize` + `mapFlags` + `entrySize`。

> **Deactivate All PDU**（`pduType = 0x6`）：`shareID` + `lengthSourceDescriptor` + `sourceDescriptor`。收到后客户端 MUST 清所有 surface、bitmap cache、offscreen cache，回到 S0。这是 Auto-Reconnect 与 Session Reconnect 的入口。

---

## 8. Fast-Path 输入与输出

Fast-Path 是 RDP 5.2 引入的"快速通道"：把 Slow-Path 的 TPKT/X.224/MCS/securityHeader 压缩成 1 字节头 + 长度 + 载荷，降低每包开销。Fast-Path **输出**（服务器→客户端）与 Fast-Path **输入**（客户端→服务器）方向相反。

### 8.1 Fast-Path 输出 PDU

**TS_FP_UPDATE_PDU**（[MS-RDPBCGR] §2.2.9.1.2）：

| 偏移 | 长度 | 字段 | 说明 |
|---|---|---|---|
| 0 | 1 | `fpOutputHeader` | 位域：`action`(2) + `numUpdates`(4) + `flags`(2) |
| 1 | 1 | `length` | 若 `action = FASTPATH_OUTPUT_ACTION_FASTPATH` 且 `flags` 含 `FASTPATH_OUTPUT_ENCRYPTED`，则此处为 2 字节长度；否则为 1 字节 |
| … | var | `updateData` | `numUpdates` 个 `TS_FP_UPDATE` |

`fpOutputHeader` 位域（位 0 在左）：

```
action    =  h        & 0x03   (0 = FASTPATH, 1 = X.224)
numUpdates = (h >> 2) & 0x0F
flags     =  h >> 6            (0x01 SECURE_CHECKSUM, 0x02 ENCRYPTED)
```

**TS_FP_UPDATE**（[MS-RDPBCGR] §2.2.9.1.2.1）：

| 偏移 | 长度 | 字段 | 说明 |
|---|---|---|---|
| 0 | 1 | `updateHeader` | 位域：`updateCode`(4) + `fragmentation`(2) + `compression`(2) |
| 1 | 1 | `compressionFlags` | 仅当 `compression = 0x2` 时存在 |
| 2 | 2 | `size` | `updateData` 长度（LE16） |
| 4 | var | `updateData` | 实际载荷 |

`updateCode` 取值：`0x0` ORDERS、`0x1` BITMAP、`0x2` PALETTE、`0x3` SYNCHRONIZE、`0x4` SURFACE_COMMANDS、`0x5` PTR_NULL、`0x6` PTR_DEFAULT、`0x7` PTR_POSITION、`0x8` COLOR_POINTER、`0x9` CACHED_POINTER、`0xA` POINTER、`0xB` LARGE_POINTER。

`fragmentation`：`0x0` SINGLE、`0x1` FIRST、`0x2` NEXT、`0x3` LAST。**分片重组**：一个 `TS_FP_UPDATE` 的 `updateData` 可跨多个 PDU；只有 FIRST 携带 `updateHeader`；重组器按 SINGLE/FIRST/NEXT/LAST 拼接，SINGLE 时清空未完成的序列。

`compression`：`0x0` 未压缩、`0x2` 压缩（`compressionFlags` 存在）。

### 8.2 Fast-Path 输入 PDU

**TS_FP_INPUT_PDU**（[MS-RDPBCGR] §2.2.8.1.2）：

| 偏移 | 长度 | 字段 | 说明 |
|---|---|---|---|
| 0 | 1 | `fpInputHeader` | 位域：`action`(2) + `numEvents`(4) + `flags`(2) |
| 1 | 1 | `length` | 1 或 2 字节（取决于 `flags`） |
| … | var | `fpInputEvents` | `numEvents` 个事件 |

`fpInputHeader` 位域（[MS-RDPBCGR] §2.2.8.1.2）：

```
action    =  h        & 0x03   (0 = FASTPATH, 3 = X.224)
numEvents = (h >> 2) & 0x0F
flags     =  h >> 6            (0x01 SECURE_CHECKSUM, 0x02 ENCRYPTED)
```

> **官方 dump 佐证**（[MS-RDPBCGR] §4.7）：`0xC4 = 0b1100_0100` → `action = 0x00`、`numEvents = 1`、`flags = 3`（SECURE_CHECKSUM + ENCRYPTED）。

**事件类型**（`eventCode`，1 字节）：

| 值 | 名称 | 载荷 |
|---|---|---|
| 0x0 | FASTPATH_INPUT_EVENT_SCANCODE | `eventFlags`(1) + `keyCode`(1) = 2 字节 |
| 0x1 | FASTPATH_INPUT_EVENT_MOUSE | `pointerFlags`(2) + `xPos`(2) + `yPos`(2) = 7 字节 |
| 0x2 | FASTPATH_INPUT_EVENT_MOUSEX | `pointerFlags`(2) + `xPos`(2) + `yPos`(2) = 7 字节 |
| 0x3 | FASTPATH_INPUT_EVENT_SYNC | `eventFlags`(1) = 1 字节 |
| 0x4 | FASTPATH_INPUT_EVENT_UNICODE | `unicodeCode`(2) = 3 字节 |
| 0x5 | FASTPATH_INPUT_EVENT_QOE | `frameTimestamp`(4) = 5 字节 |
| 0x6 | FASTPATH_INPUT_EVENT_RELPOINTER | `pointerFlags`(2) + `xDelta`(2) + `yDelta`(2) = 7 字节 |

**键盘事件**（[MS-RDPBCGR] §2.2.8.1.2.2.1）：`eventFlags` 位 `0x01` KBDFLAGS_RELEASE（key-up，未置位 = key-down）、`0x02` KBDFLAGS_EXTENDED（扩展扫描码，右 ALT/CTRL、导航簇）、`0x04` KBDFLAGS_EXTENDED1（PAUSE 键序列用）。`keyCode` 是 set-1 扫描码（来自 `MapVirtualKeyW(vk, MAPVK_VK_TO_VSC)`），**不是**虚拟键码。

**鼠标事件**（[MS-RDPBCGR] §2.2.8.1.1.3.1.1）：`pointerFlags` 位 `0x8000` PTRFLAGS_DOWN、`0x1000/0x2000/0x4000` BUTTON1/2/3、`0x0800` PTRFLAGS_MOVE、`0x0200` PTRFLAGS_WHEEL、`0x0400` PTRFLAGS_HWHEEL、`0x01FF` PTRFLAGS_WHEEL_ROTATION（9 位二进制补码，**负数是旋转字段内的符号位，不是独立标志**）。

> **MOUSEX 与 MOUSE 的按钮位不同**：MOUSEX 的 `pointerFlags` 是 `PTRXFLAGS`，X1/X2 = `0x0001/0x0002`；若按 PTRFLAGS 解码会把 X1/X2 误读成左/右键。

**Sync 事件**（[MS-RDPBCGR] §2.2.8.1.2.2.5）：`eventFlags` 位 `0x01` SYNC_SCROLL_LOCK、`0x02` SYNC_NUM_LOCK、`0x04` SYNC_CAPS_LOCK、`0x08` SYNC_KANA_LOCK。

**QoE 事件**（[MS-RDPBCGR] §2.2.8.1.2.2.6）：`frameTimestamp`（4 字节），客户端回报"我处理完第 N 帧的时间戳"，用于服务器测端到端延迟。

### 8.3 Fast-Path 输入事件流转

```mermaid
flowchart LR
    subgraph 本地["客户端本地"]
        K["键盘驱动"] --> KE["WM_KEYDOWN/UP<br/>WM_SYSKEYDOWN/UP"]
        M["鼠标驱动"] --> ME["WM_MOUSEMOVE<br/>WM_LBUTTONDOWN/UP"]
        W["滚轮"] --> WE["WM_MOUSEWHEEL<br/>WM_MOUSEHWHEEL"]
    end

    subgraph 转换["事件转换层"]
        KE --> KT["取扫描码<br/>lParam bits16..23<br/>回退 MapVirtualKeyW"]
        KT --> KF["置 KBDFLAGS_EXTENDED<br/>bit24"]
        ME --> MP["绝对坐标 x,y"]
        W --> MW["旋转值 9-bit<br/>二进制补码"]
    end

    subgraph 封装["Fast-Path 封装"]
        KF --> EV["TS_FP_INPUT_EVENT<br/>eventCode=0 + flags + keyCode"]
        MP --> EV2["TS_FP_INPUT_EVENT<br/>eventCode=1 + ptrFlags + x + y"]
        MW --> EV3["TS_FP_INPUT_EVENT<br/>eventCode=1 + WHEEL + rotation"]
        EV --> PDU["TS_FP_INPUT_PDU<br/>fpInputHeader + length + events"]
        EV2 --> PDU
        EV3 --> PDU
    end

    PDU -->|"Enhanced 安全"| TLS["TLS record"]
    PDU -->|"Standard 安全"| SEC["securityHeader + RC4"]
    TLS --> S["服务器 :3389"]
    SEC --> S
```

**图 7 解读**：输入事件从 Win32 消息进入，经"扫描码提取 → 事件封装 → Fast-Path PDU 打包 → 安全层"四步到达服务器。关键转换是**扫描码来自 lParam bits16..23，不是 wParam**（IME 激活时 wParam 可能是 VK_PROCESSKEY 0xE5）；扩展键标志来自 lParam bit24；滚轮的负数是 9 位旋转字段内的符号位，不能当独立标志 OR 进 pointerFlags。

### 8.4 Slow-Path vs Fast-Path 图形更新分发

```mermaid
flowchart TB
    subgraph 服务器["服务器侧图形管线"]
        R["渲染引擎"] --> U["更新队列"]
        U --> D{"带宽/能力判断"}
        D -->|"高带宽 + Fast-Path 能力"| FP["Fast-Path Update PDU"]
        D -->|"低带宽 / 兼容模式"| SP["Slow-Path Update PDU"]
    end

    subgraph FP["Fast-Path 路径"]
        FP --> F1["updateCode=BITMAP<br/>TS_BITMAP_DATA"]
        FP --> F2["updateCode=ORDERS<br/>绘制订单"]
        FP --> F3["updateCode=PALETTE<br/>调色板"]
        FP --> F4["updateCode=SURFACE_COMMANDS<br/>RemoteFX 块"]
        FP --> F5["updateCode=SYNCHRONIZE"]
        FP --> F6["updateCode=POINTER*"]
    end

    subgraph SP["Slow-Path 路径"]
        SP --> S1["PDUTYPE2_UPDATE<br/>TS_UPDATE_PDU"]
        S1 --> S2["TS_BITMAP_DATA<br/>+ Compressed Data Header"]
    end

    F1 --> C["客户端 Fast-Path 重组器"]
    F2 --> C
    F3 --> C
    F4 --> C
    F5 --> C
    F6 --> C
    S2 --> C
    C --> G["图形解码器"]
```

**图 8 解读**：服务器按带宽与能力选择路径。Fast-Path 把更新类型压到 4 bit（`updateCode`），支持分片（SINGLE/FIRST/NEXT/LAST）与压缩；Slow-Path 走 `PDUTYPE2_UPDATE` + `TS_SHAREDATAHEADER`，支持 MPPC 压缩（`compressedType` 字段）。两条路径最终都进同一个图形解码器。Fast-Path 的优势是每包开销从 ~20 字节降到 2-3 字节，在高帧率场景下差异显著。

---

## 9. 图形解码

RDP 的位图更新走 `TS_BITMAP_DATA`（[MS-RDPBCGR] §2.2.9.1.1.3.1.2）：`destLeft/destTop/destRight/destBottom`（4×LE16）+ `width/height/bitsPerPixel`（3×LE16）+ `flags`（LE16）+ 可选 `bitmapLength` + 可选 Compressed Data Header + `bitmapDataStream`。

`flags`：`0x0001` BITMAP_COMPRESSION（压缩）、`0x0400` NO_BITMAP_COMPRESSION_HDR（无压缩头）。

### 9.1 未压缩位图（bottom-up + 4 字节行对齐）

**线格式**（[MS-RDPBCGR] §2.2.9.1.1.3.1.2.3）：行**自底向上**（bottom-up），每行像素数据后填充到 **4 字节边界**。`bitsPerPixel` 支持 8/15/16/24/32。

```
行序：height-1, height-2, ..., 1, 0   （bottom-up）
每行：像素数据 + pad(0..3)             （4 字节对齐）
```

解码步骤：
1. 计算 `rowSize = ((width * bpp + 31) / 32) * 4`（4 字节对齐后的行字节数）。
2. 从 `data[height-1 * rowSize]` 开始读第 0 行（最底行）。
3. 输出时翻转为 top-down。

> **实现陷阱**：24bpp 时每行 `width * 3` 字节，需补 0-3 字节到 4 的倍数；32bpp 时每行 `width * 4` 字节天然对齐。8bpp 需要调色板（`palette` 256×3 RGB 字节）。

### 9.2 Interleaved RLE（[MS-RDPBCGR] §2.2.9.1.1.3.1.2.4）

Interleaved RLE 是 RDP 5.0 的位图压缩格式，支持 8/15/16/24 bpp。压缩流由"顺序码"（order code）驱动，顺序码分两类：

| 顺序码 | 名称 | 语义 |
|---|---|---|
| `REGULAR_BG_RUN` | 常规背景行程 | 背景色重复 N 次 |
| `LARGE_BG_RUN` | 大背景行程 | 背景色重复 N 次（N 用 2 字节） |
| `MEGABG_RUN` | 超大背景行程 | N 用 3 字节 |
| `REGULAR_FG_RUN` | 常规前景行程 | 前景色重复 N 次 |
| `LARGE_FG_RUN` | 大前景行程 | 前景色重复 N 次（2 字节） |
| `MEGA_FG_RUN` | 超大前景行程 | N 用 3 字节 |
| `REGULAR_FGBG_IMAGE` | 常规前景/背景图像 | 交替前景/背景像素 |
| `LARGE_FGBG_IMAGE` | 大前景/背景图像 | 2 字节长度 |
| `MEGA_FGBG_IMAGE` | 超大前景/背景图像 | 3 字节长度 |
| `REGULAR_COLOR_RUN` | 常规颜色行程 | 任意颜色重复 N 次 |
| `LARGE_COLOR_RUN` | 大颜色行程 | 2 字节长度 |
| `MEGA_COLOR_RUN` | 超大颜色行程 | 3 字节长度 |
| `REGULAR_COLOR_IMAGE` | 常规颜色图像 | 原始像素序列 |
| `LARGE_COLOR_IMAGE` | 大颜色图像 | 2 字节长度 |
| `MEGA_COLOR_IMAGE` | 超大颜色图像 | 3 字节长度 |
| `SPECIAL_FGBG_1 / 2` | 特殊前景/背景 | 1 字节编码 |
| `SPECIAL_COLOR_1 / 2` | 特殊颜色 | 1 字节编码 |
| `WHITE` / `BLACK` | 白/黑 | 单像素 |

每个顺序码的首字节低 4 位是"行程长度编码"（`0x0` 表示长度在后续字节）。解码器按顺序码逐像素填充，直到填满 `width * height`。

### 9.3 RDP 6.0 Planar（CLL/CS/RLE + AYCoCg）

RDP 6.0 引入 planar 压缩（[MS-RDPEGDI] §2.2.2.5），格式头 `RDP6_BITMAP_STREAM.FormatHeader`（1 字节）：

| 位 | 字段 | 说明 |
|---|---|---|
| 0-2 | `CLL`（Color Loss Level） | 0 → ARGB，1-7 → AYCoCg |
| 3 | `CS`（Chroma Subsampling） | 色度子采样 |
| 4 | `B`（RLE） | 平面是否用 RLE |
| 5 | `C`（No Alpha） | 无 alpha 平面 |
| 6-7 | reserved | |

平面顺序：`AlphaPlane?` + `Luma/RedPlane` + `Orange/GreenPlane` + `Green/BluePlane` + `Pad?`。每个平面要么是原始字节，要么是 `RDP6_RLE_SEGMENTS` 流（按行解码，段不跨行）。

**AYCoCg 色彩空间**：CLL > 0 时使用。AYCoCg 把 RGB 投影到亮度（Y）、色度（Co = R−B，Cg = G−(R+B)/2），比 RGB 更适合有损压缩。CLL 控制量化损失级别（0 = 无损 ARGB，1-7 = 有损 AYCoCg，级别越高损失越大）。

**RDP6 RLE 段**（[MS-RDPEGDI] §2.2.2.5.1.2）：行 0 绝对编码；行 ≥1 用相对上一行的有符号增量；每行起始像素重置为 0，行程重复它。

### 9.4 NSCodec

NSCodec（[MS-RDPNSC]）是 RDP 8.0 的位图编解码器，支持 8/16/32 bpp。它的核心是"平面化 + RLE"：把位图按颜色平面拆开，每个平面独立 RLE 编码，再用 `CbPlane`/`CrPlane` 做色度子采样。NSCodec 在低带宽下比 Interleaved RLE 更高效，是 RDP 8.0 的默认编解码器。

> **实现状态**：本仓库 RTSC 的 `src/proto/nsc.cpp` 实现了结构层 + RLE 解码，但**未经真机验证**（仅自造流测试）。

### 9.5 编解码器选择

| 编解码器 | 协议 | 启用条件 |
|---|---|---|
| 未压缩 | [MS-RDPBCGR] §2.2.9.1.1.3.1.2.3 | 始终可用 |
| Interleaved RLE | [MS-RDPBCGR] §2.2.9.1.1.3.1.2.4 | 8/15/16/24 bpp |
| RDP 6.0 Planar | [MS-RDPEGDI] §2.2.2.5 | 32 bpp + `bitmapCompressionFlag` |
| NSCodec | [MS-RDPNSC] | `CODEC_GUID_NSCODEC` 能力 |
| RemoteFX | [MS-RDPRFX] | EGFX DVC + `CODEC_GUID_REMOTEFX` |
| ClearCodec | [MS-RDPEGFX] | EGFX DVC + `CODEC_GUID_CLEARCODEC` |
| Progressive V1/V2 | [MS-RDPEGFX] | EGFX DVC + Progressive 能力 |

---

## 10. 绘制订单（Orders）

绘制订单（Drawing Orders）是 RDP 的"图元命令流"：服务器不发整张位图，而是发"在 (x,y) 画一个 8×8 的块""用画笔填充矩形""拷贝一块缓存位图"等命令。订单比位图高效得多，是 RDP 图形的核心。

### 10.1 订单更新与 OrderHeader

订单走 `PDUTYPE2_UPDATE` → `TS_UPDATE_ORDERS_PDU`（[MS-RDPBCGR] §2.2.9.1.1.3.1.1）。每个订单以 **OrderHeader** 开头（[MS-RDPEGDI] §2.2.2.2.1.1）：

| 偏移 | 长度 | 字段 | 说明 |
|---|---|---|---|
| 0 | 1 | `controlFlags` | 位域：`TS_STANDARD`(0x01)、`TS_SECONDARY`(0x02)、`TS_BOUNDS`(0x04)、`TS_DELTA_COORDINATES`(0x08)、`TS_ZERO_BOUNDS_DELTAS`(0x10)、`TS_ZERO_FIELD_BYTE_BIT0`(0x20)、`TS_ZERO_FIELD_BYTE_BIT1`(0x40)、`TS_ZERO_FIELD_BYTE_BIT2`(0x80) |
| 1 | 1 | `orderType` | 订单类型（仅 primary） |
| … | var | 订单体 | |

`controlFlags` 三类判定：
- `TS_STANDARD (0x01)` 置位 → **primary order**（主订单）。
- `TS_STANDARD | TS_SECONDARY (0x01|0x02)` → **secondary order**（次订单，如 Cache Bitmap）。
- **仅 `TS_SECONDARY (0x02)`** → **alternate secondary order**（头结构不同）。

**Primary Orders** 类型（`orderType`）：

| 值 | 名称 | 语义 |
|---|---|---|
| 0x00 | TS_PATBLT | 图案填充矩形 |
| 0x01 | TS_SCRBLT | 屏幕到屏幕 blt |
| 0x02 | TS_DRAW_NINEGRID | 九宫格绘制 |
| 0x03 | TS_MULTI_DRAW_NINEGRID | 多重九宫格 |
| 0x04 | TS_LINETO | 画线 |
| 0x05 | TS_OPAQUERECT | 不透明矩形 |
| 0x06 | TS_SAVEBITMAP | 保存位图 |
| 0x07 | TS_WTBLT | 透明 blt |
| 0x08 | TS_MEMBLT | 内存位图 blt |
| 0x09 | TS_MEM3BLT | 三色内存 blt |
| 0x0A | TS_MULTIDSTBLT | 多重目标 blt |
| 0x0B | TS_MULTIPATBLT | 多重图案 blt |
| 0x0C | TS_MULTISCRBLT | 多重屏幕 blt |
| 0x0D | TS_MULTIOPAQUERECT | 多重不透明矩形 |
| 0x0E | TS_FAST_INDEX | 快速索引 |
| 0x0F | TS_POLYGONSC | 多边形 |
| 0x10 | TS_POLYGONCB | 多边形（带画笔） |
| 0x11 | TS_POLYLINE | 折线 |
| 0x12 | TS_FAST_GLYPH | 快速字形 |
| 0x13 | TS_ELLIPSESC | 椭圆 |
| 0x14 | TS_ELLIPSECB | 椭圆（带画笔） |
| 0x15 | TS_INDEX | 索引 |

**Secondary Orders** 用 `SECONDARY_DRAWING_ORDER_HEADER`（[MS-RDPEGDI] §2.2.2.2.1.2.1）：`controlFlags(1)` + `orderLength(2, signed)` + `extraFlags(2)` + `orderType(1)` + `orderData`。

> **`orderLength` 语义**（规范原文）："A 16-bit, signed integer. The encoded length in bytes of the secondary drawing order, including the size of the header. When constructing the order, the value in the orderLength field MUST be **13 bytes less than the actual order length**." → **实际长度 = `orderLength + 13`**。因此 secondary order 可被安全跳过（primary order 长度不可知，不可跳过）。

Secondary order 类型：`TS_CACHE_BITMAP_UNCOMPRESSED 0x00`、`TS_CACHE_COLOR_TABLE 0x01`、`TS_CACHE_BITMAP_COMPRESSED 0x02`、`TS_CACHE_GLYPH 0x03`、`TS_CACHE_BITMAP_UNCOMPRESSED_REV2 0x04`、`TS_CACHE_BITMAP_COMPRESSED_REV2 0x05`、`TS_CACHE_BRUSH 0x07`、`TS_CACHE_BITMAP_COMPRESSED_REV3 0x08`。

### 10.2 fieldFlags 与字段省略

Primary order 用 `fieldFlags`（1 或 2 字节位图）标记哪些字段存在。`controlFlags` 的 `TS_ZERO_FIELD_BYTE_BIT0/1/2` 决定 `fieldFlags` 占 1/2/3 字节。字段按固定顺序编码，`fieldFlags` 置位的才出现。例如 `TS_PATBLT` 的字段顺序：`x`、`y`、`cx`、`cy`、`bRop`、`brushOrgX/Y`、`brushStyle`、`brushHatch`、`brushExtra`。

`TS_DELTA_COORDINATES (0x08)` 置位时，坐标用**增量编码**（相对上一订单的坐标），每个坐标是 1 字节有符号数（`-127..127`），0 表示"不变"。

### 10.3 Bounds 与裁剪

`TS_BOUNDS (0x04)` 置位时，订单携带 `TS_BOUNDS` 结构（`left`/`top`/`right`/`bottom`，4×LE16 或增量编码），客户端 MUST 把绘制裁剪到该矩形。`TS_ZERO_BOUNDS_DELTAS (0x10)` 置位时，bounds 增量全为 0，可省略增量字节。

### 10.4 Cache Bitmap Rev2 / Rev3

**Cache Bitmap Rev2**（[MS-RDPEGDI] §2.2.2.2.1.2.3）是 RDP 5.0 引入的位图缓存格式，支持持久键（跨会话缓存）：

```
extraFlags: cacheId(3) | bitsPerPixelId(4) | flags(9)
flags: HEIGHT_SAME_AS_WIDTH(0x01) | PERSISTENT_KEY_PRESENT(0x02) | NO_BITMAP_COMPRESSION_HDR(0x08) | DO_NOT_CACHE(0x10)
order body: [key1(4) + key2(4)] + width + height + bitmapLength + cacheIndex + bitmapComprHdr? + bitmapDataStream
```

`bitsPerPixelId`：`0x3`=8bpp、`0x4`=16bpp、`0x5`=24bpp、`0x6`=32bpp。

**Cache Bitmap Rev3**（[MS-RDPEGDI] §2.2.2.2.1.2.8）是 RDP 8.0 格式，用 `TS_BITMAP_DATA_EX`：

```
extraFlags: cacheId(3) | bitsPerPixelId(4) | flags(9)
flags: IGNORABLE(0x08) | DO_NOT_CACHE(0x10)
order body: cacheIndex(2) + key1(4) + key2(4) + TS_BITMAP_DATA_EX
```

> **`DO_NOT_CACHE` 语义**：`cacheIndex` MUST 被忽略，位图 MUST 放入指定 cacheId 的**最后一个条目**（即 `BITMAPCACHE_WAITING_LIST_INDEX = 32767`）。

### 10.5 MemBlt / Mem3Blt

**MemBlt**（`TS_MEMBLT`，0x08）：从位图缓存拷贝一块到屏幕。字段：`x`、`y`、`cx`、`cy`、`bRop`、`cacheId`、`cacheIndex`。`bRop` 是 ROP3（三操作数光栅操作码）。

**Mem3Blt**（`TS_MEM3BLT`，0x09）：MemBlt 的三色版本，额外携带 `brushStyle`/`brushHatch`/`brushColor`，用于带图案填充的 blt。

**ROP3**（[MS-RDPBCGR] §2.2.7.1.3.1.5.1）：256 个三操作数光栅操作码，编码 `PSaPPa` 形式（P = 图案，S = 源，D = 目标）。常见值：`0xCC` SRCCOPY（直接拷贝）、`0xF0` PATCOPY（图案填充）、`0x66` SRCAND、`0x88` SRCAND、`0xEE` SRCPAINT、`0x00` BLACKNESS、`0xFF` WHITENESS。

### 10.6 订单解码流程

```mermaid
flowchart TB
    IN["订单流字节"] --> OH["读 controlFlags"]
    OH --> CH{"判定类型"}
    CH -->|"TS_STANDARD"| PR["Primary Order"]
    CH -->|"TS_STANDARD|TS_SECONDARY"| SEC["Secondary Order"]
    CH -->|"仅 TS_SECONDARY"| ALT["Alternate Secondary"]
    PR --> FT["读 fieldFlags"]
    FT --> FI["按 fieldFlags 读字段"]
    FI --> BD{"TS_BOUNDS?"}
    BD -->|"是"| BO["读 bounds 并裁剪"]
    BD -->|"否"| AP["应用订单"]
    BO --> AP
    SEC --> SL["读 orderLength + 13"]
    SL --> ST{"orderType"}
    ST -->|"CACHE_BITMAP_REV2/3"| CB["解码缓存位图"]
    ST -->|"CACHE_BRUSH"| BR["解码缓存画笔"]
    ST -->|"CACHE_GLYPH"| GL["解码字形"]
    CB --> AP
    BR --> AP
    GL --> AP
    AP --> OUT["绘制到 surface"]
```

**图 9 解读**：订单解码分三条路径。Primary order 用 `fieldFlags` 做字段省略，用 bounds 做裁剪；Secondary order 用 `orderLength + 13` 做长度定位（可安全跳过）；Alternate secondary 头结构不同。三条路径最终都进同一个"应用订单"阶段，由渲染引擎把图元画到 surface 上。

---

## 11. 静态虚拟通道

RDP 的静态虚拟通道（Static Virtual Channels）在 MCS 连接建立阶段由客户端在 `TS_UD_CS_NET` 里声明，服务器在 `TS_UD_SC_NET` 里分配通道号。每个通道承载一种外围设备或功能。

### 11.1 通道 PDU 分帧（CHANNEL_PDU_HEADER）

所有虚拟通道数据都走 MCS Send Data，`userData` 内是 `securityHeader` + `channelPduHeader` + `virtualChannelData`（[MS-RDPBCGR] §2.2.6.1）：

**CHANNEL_PDU_HEADER**（8 字节）：

| 偏移 | 长度 | 字段 | 说明 |
|---|---|---|---|
| 0 | 4 | `length` | 整个通道 PDU 总长（含本 8 字节头） |
| 4 | 4 | `flags` | 位域：`CHANNEL_FLAG_FIRST 0x01`、`CHANNEL_FLAG_LAST 0x02`、`CHANNEL_FLAG_SHOW_PROTOCOL 0x10`、`CHANNEL_FLAG_SUSPEND 0x20`、`CHANNEL_FLAG_RESUME 0x40`、`CHANNEL_PACKET 0x80` |

**分帧重组规则**（[MS-RDPBCGR] §2.2.6.1）：
- 一条消息可拆成多个 PDU；每个 PDU 的 `length` 字段相同（都是消息总长）。
- `CHANNEL_FLAG_FIRST` 置位表示新消息开始；`CHANNEL_FLAG_LAST` 置位表示消息结束。
- 重组器按 `length` 分配缓冲区，累加各 PDU 的载荷，直到 FIRST..LAST 完整。
- `CHANNEL_FLAG_FIRST` 在消息未结束时再次出现 = 分帧错误（前一条消息丢失）。

### 11.2 主要静态通道

| 通道 | 规范 | 功能 |
|---|---|---|
| rdpdr | [MS-RDPEFS] | 设备重定向（磁盘/打印机/串口/智能卡） |
| cliprdr | [MS-RDPECLIP] | 剪贴板重定向 |
| rdpsnd | [MS-RDPEA] | 音频重定向 |
| rail | [MS-RDPERP] | RemoteApp（应用虚拟化） |
| drdynvc | [MS-RDPEDYC] | 动态虚拟通道（见第 12 节） |
| rdpusb | [MS-RDPEUSB] | USB 设备重定向 |
| rdpdr | [MS-RDPESC] | 智能卡重定向 |

**cliprdr**（[MS-RDPECLIP]）：PDU 用 `msgType`（`CB_FORMAT_LIST 0x0001`、`CB_FORMAT_DATA_REQUEST 0x0003`、`CB_FORMAT_DATA_RESPONSE 0x0004` 等）+ `msgLen` + `data`。剪贴板格式用 `formatId` 标识，支持标准格式（CF_TEXT/CF_UNICODETEXT/CF_DIB）与自定义格式。

**rdpdr**（[MS-RDPEFS]）：PDU 用 `Component`（`RDPDR_CTYP_CORE 0x4472`、`RDPDR_CTYP_PRN 0x5052`）+ `PacketId`（`PAKID_CORE_SERVER_ANNOUNCE 0x496E`、`PAKID_CORE_CLIENTID_CONFIRM 0x4343` 等）。设备重定向走"请求-响应"模式，每个设备有独立的 `DeviceId`。

**rdpsnd**（[MS-RDPEA]）：PDU 用 `SNDPROLOG`（`msgType` + `bPad` + `BodySize`）。`msgType` 取值：`SNDC_CLOSE 0x01`、`SNDC_WAVE 0x02`、`SNDC_SETVOLUME 0x03`、`SNDC_SETING 0x04`、`SNDC_WAVECONFIRM 0x05`、`SNDC_TRAINING 0x06`、`SNDC_FORMATS 0x07`、`SNDC_CRYPTKEY 0x08`、`SNDC_WAVECRYPT 0x09`、`SNDC_UDPWAVE 0x0A`、`SNDC_UDPWAVELAST 0x0B`、`SNDC_QUALITYMODE 0x0C`、`SNDC_WAVE2 0x0D`。双方先交换支持的音频格式（`AUDIO_FORMAT` 列表），再进入 `SNDC_WAVE` 流。

**rail**（[MS-RDPERP]）：RemoteApp 把远程应用窗口映射到本地桌面。PDU 用 `RDP_RAIL_PDU_HEADER`（`orderType` + `orderLength`）。`orderType` 取值：`TS_RAIL_ORDER_SYSPARAM 0x01`、`TS_RAIL_ORDER_ACTIVATE 0x02`、`TS_RAIL_ORDER_EXEC 0x03`、`TS_RAIL_ORDER_GET_APPID_REQ 0x04` 等。

### 11.3 通道压缩

`CHANNEL_OPTION_COMPRESS_RDP (0x00800000)` 或 `CHANNEL_OPTION_COMPRESS (0x00400000)` 置位时，通道数据用 MPPC（[MS-RDPEGDI] §3.1.8）压缩。`CHANNEL_PDU_HEADER.flags` 的 `CHANNEL_PACKET (0x80)` 表示该 PDU 是压缩包。

---

## 12. 动态虚拟通道 drdynvc（[MS-RDPEDYC]）

静态通道在连接建立时一次性声明；动态虚拟通道（Dynamic Virtual Channel，DVC）允许在会话**运行期**按需创建/销毁通道。drdynvc 是 DVC 的"管理器"，它本身是一个静态通道，内部再动态创建子通道（如 RDPGFX、rail、rdpusb）。

### 12.1 DYNVC_HEADER

所有 drdynvc PDU 以 **DYNVC_HEADER**（1 字节）开头（[MS-RDPEDYC] §2.2）：

| 位 | 字段 | 说明 |
|---|---|---|
| 0-1 | `CbId` | ChannelId 的字节数（0=1, 1=2, 2=4） |
| 2-3 | `Sp` | 优先级/流（0=最高，3=最低） |
| 4-7 | `Cmd` | 命令码 |

`Cmd` 取值：

| 值 | 名称 | 说明 |
|---|---|---|
| 0x01 | DYNVC_CAPS | 能力交换 |
| 0x02 | DYNVC_CREATE_REQ | 创建请求 |
| 0x03 | DYNVC_DATA_FIRST | 数据首片 |
| 0x04 | DYNVC_DATA | 数据 |
| 0x05 | DYNVC_CLOSE | 关闭 |
| 0x06 | DYNVC_CAPS_RSP | 能力响应（v2/v3） |
| 0x07 | DYNVC_CREATE_RSP | 创建响应 |
| 0x08 | DYNVC_DATA_FIRST_COMPRESSED | 压缩数据首片（v3） |
| 0x09 | DYNVC_DATA_COMPRESSED | 压缩数据（v3） |
| 0x0A | DYNVC_SOFT_SYNC_REQUEST | Soft-Sync 请求 |
| 0x0B | DYNVC_SOFT_SYNC_RESPONSE | Soft-Sync 响应 |

> **实现陷阱**：`DYNVC_CAPS` PDU **没有 ChannelId**（[MS-RDPEDYC] §2.2.1），其后是 `Pad(1)` + `Version(2)` + 可选 `PriorityCharge0..3`。把它当通用 PDU 解析会把 Pad/Version 误读成 ChannelId。

### 12.2 能力交换

客户端发 `DYNVC_CAPS_REQ`（Cmd=0x01，Version=1/2/3），服务器回 `DYNVC_CAPS_RSP`（Cmd=0x06，Version + Pad）。版本 3 引入压缩 DVC 数据。客户端 MUST 用支持的最高版本应答（[MS-RDPEDYC] §3.2.3.1.4）。

### 12.3 通道创建

**DYNVC_CREATE_REQ**（Cmd=0x02，客户端→服务器）：`ChannelId`（服务端生成，连接内唯一）+ `ChannelName`（NUL 结尾 ANSI 字符串，如 `"Microsoft::Windows::RDS::Graphics"`）。

**DYNVC_CREATE_RSP**（Cmd=0x07，服务器→客户端）：`ChannelId` + `CreationStatus`（32 位有符号 HRESULT，0 或正数 = 成功，负数 = 失败）。

**DYNVC_CLOSE**（Cmd=0x05，双向）：`ChannelId`。同一 PDU 兼作关闭请求与关闭响应。

### 12.4 数据传输

**DYNVC_DATA_FIRST**（Cmd=0x03）：`ChannelId` + `Length(4)` + 数据首片。`Length` 是消息未压缩总长。

**DYNVC_DATA**（Cmd=0x04）：`ChannelId` + 数据片。

**DYNVC_DATA_FIRST_COMPRESSED**（Cmd=0x08，v3）：`ChannelId` + `Length`（Len 字段选 1/2/4 字节，Len=3 非法）+ 压缩数据。

**DYNVC_DATA_COMPRESSED**（Cmd=0x09，v3）：`ChannelId` + 压缩数据（无 Length）。

压缩数据是 `RDP_SEGMENTED_DATA` / `RDP8_BULK_ENCODED_DATA`，压缩类型 `RDP8_LITE (0x06)`，历史缓冲 8192 字节，段上限 8192。每个通道 MUST 使用独立的压缩上下文（[MS-RDPEDYC] §3.1.5.3）。

### 12.5 drdynvc 状态机

```mermaid
stateDiagram-v2
    [*] --> Idle: 通道未创建
    Idle --> Creating: 发 DYNVC_CREATE_REQ
    Creating --> Open: 收到 CREATE_RSP(Status=0)
    Creating --> Idle: 收到 CREATE_RSP(Status<0)
    Open --> Reassembling: 收到 DATA_FIRST
    Reassembling --> Open: 收满 Length 字节
    Open --> Closing: 发 DYNVC_CLOSE
    Closing --> Closed: 收到对端 CLOSE
    Open --> Closed: 收到对端 CLOSE
    Closed --> Idle: ChannelId 可被复用
    Open --> Compressed: v3 + 收到 DATA_FIRST_COMPRESSED
    Compressed --> Open: 解压完成
```

**图 10 解读**：drdynvc 通道有明确的生命周期。创建是"请求-响应"模式；数据传输分"首片带 Length、后续片不带"；关闭是双向的（同一 PDU 兼作请求与响应）；v3 引入压缩路径，压缩上下文按通道隔离。`ChannelId` 在关闭后可被服务端复用，向已关闭 id 写数据是协议错误。

---

## 13. RDPGFX：RemoteFX over DVC（[MS-RDPEGFX]）

RDPGFX（Remote Desktop Protocol: Graphics Pipeline Extension）是 RDP 8.0 引入的"图形管线"：它把 RemoteFX 编解码器、Surface 管理、帧确认全部跑在一条**动态虚拟通道**上，通道名 `Microsoft::Windows::RDS::Graphics`。

### 13.1 启用条件

客户端在 `TS_UD_CS_CORE.earlyCapabilityFlags` 置 `RNS_UD_CS_SUPPORT_DYNVC_GFX_PROTOCOL (0x0100)`，服务器在 `RDP_NEG_RSP.flags` 置 `DYNVC_GFX_PROTOCOL_SUPPORTED (0x02)`。两者都置位才会启动 RDPGFX 通道。

### 13.2 RDPGFX_HEADER

每个 RDPGFX PDU 以 **RDPGFX_HEADER**（8 字节）开头（[MS-RDPEGFX] §2.2.1.5）：

| 偏移 | 长度 | 字段 | 说明 |
|---|---|---|---|
| 0 | 2 | `cmdId` | 命令码 |
| 2 | 2 | `flags` | 标志 |
| 4 | 4 | `pduLength` | 整个 PDU 长度（含 8 字节头） |

`cmdId` 取值（[MS-RDPEGFX] §2.2.1.5）：

| 值 | 名称 | 说明 |
|---|---|---|
| 0x0001 | WIRE_TO_SURFACE_1 | 编码位图块（v1） |
| 0x0002 | WIRE_TO_SURFACE_2 | 编码位图块（v2） |
| 0x0003 | DELETE_ENCODING_CONTEXT | 删除编码上下文 |
| 0x0004 | SOLID_FILL | 纯色填充 |
| 0x0005 | SURFACE_TO_SURFACE | Surface 间拷贝 |
| 0x0006 | SURFACE_TO_CACHE | Surface 到缓存 |
| 0x0007 | CACHE_TO_SURFACE | 缓存到 Surface |
| 0x0008 | EVICT_CACHE_ENTRY | 驱逐缓存条目 |
| 0x0009 | CREATE_SURFACE | 创建 Surface |
| 0x000A | DELETE_SURFACE | 删除 Surface |
| 0x000B | START_FRAME | 帧开始 |
| 0x000C | END_FRAME | 帧结束 |
| 0x000D | FRAME_ACKNOWLEDGE | 帧确认 |
| 0x000E | RESET_GRAPHICS | 重置图形管线 |
| 0x000F | MAP_SURFACE_TO_OUTPUT | 映射到输出 |
| 0x0010 | CACHE_IMPORT_OFFER | 缓存导入提供 |
| 0x0011 | CACHE_IMPORT_REPLY | 缓存导入响应 |
| 0x0012 | CAPS_ADVERTISE | 能力广告（客户端→服务器） |
| 0x0013 | CAPS_CONFIRM | 能力确认（服务器→客户端） |
| 0x0015 | MAP_SURFACE_TO_WINDOW | 映射到窗口 |
| 0x0016 | QOE_FRAME_ACKNOWLEDGE | QoE 帧确认 |
| 0x0017 | MAP_SURFACE_TO_SCALED_OUTPUT | 映射到缩放输出 |
| 0x0018 | MAP_SURFACE_TO_SCALED_WINDOW | 映射到缩放窗口 |

### 13.3 能力交换（CAPS_ADVERTISE / CAPS_CONFIRM）

**RDPGFX_CAPS_ADVERTISE_PDU**（0x0012，[MS-RDPEGFX] §2.2.3）：`capsSetCount(2)` + 若干 `RDPGFX_CAPSET`。

**RDPGFX_CAPSET**：`version(4)` + `capsDataLength(4)` + `flags(4)`。

`version` 取值（RDPGFX_CAPVERSION_*，[MS-RDPEGFX] §2.2.3.1–§2.2.3.10）：`0x00080004` VERSION8、`0x00080105` VERSION81、`0x000A0002` VERSION10、`0x000A0100` VERSION101、`0x000A0200` VERSION102、`0x000A0301` VERSION103、`0x000A0400` VERSION104、`0x000A0502` VERSION105、`0x000A0600` VERSION106、`0x000A0701` VERSION107。

`flags` 位（RDPGFX_CAPS_FLAG_*）：`0x00000001` THINCLIENT（用 RemoteFX 而非 Progressive）、`0x00000002` SMALL_CACHE（小缓存模式）、`0x00000010` AVC420_ENABLED、`0x00000020` AVC_DISABLED、`0x00000040` AVC_THINCLIENT、`0x00000080` SCALEDMAP_DISABLE。

**RDPGFX_CAPS_CONFIRM_PDU**（0x0013）：`capsSet`（单个 `RDPGFX_CAPSET`，无 count）。服务器选中的版本。客户端 MUST 忽略不在已知集合里的版本（[MS-RDPEGFX] §3.3.5.19）。

### 13.4 WIRE_TO_SURFACE 1 / 2

**WIRE_TO_SURFACE_1**（0x0001，[MS-RDPEGFX] §2.2.2.1）：把编码后的位图块直接放进 Surface。字段：`surfaceId(2)` + `codecId(2)` + `pixelFormat(1)` + `destRect(8)` + `bitmapDataLength(4)` + `bitmapData(variable)`。`destRect` 是 `RDPGFX_RECT16`（`left`/`top`/`right`/`bottom`，4×LE16），同时给出目标点与位图宽高。

**WIRE_TO_SURFACE_2**（0x0002，[MS-RDPEGFX] §2.2.2.2）：v2 版本，支持持久压缩上下文。字段：`surfaceId(2)` + `codecId(2)` + `codecContextId(4)` + `pixelFormat(1)` + `bitmapDataLength(4)` + `bitmapData(variable)`。注意 v2 用 `codecContextId` 而非 `destRect`，宽高信息在编码流内。

`codecId` 取值（[MS-RDPEGFX] §2.2.2.1）：

| 值 | 名称 | 说明 |
|---|---|---|
| `0x0000` | RDPGFX_CODECID_UNCOMPRESSED | 未压缩 |
| `0x0003` | RDPGFX_CODECID_CAVIDEO | RemoteFX Codec |
| `0x0008` | RDPGFX_CODECID_CLEARCODEC | ClearCodec |
| `0x0009` | RDPGFX_CODECID_CAPROGRESSIVE | RemoteFX Progressive（v2 用） |
| `0x000A` | RDPGFX_CODECID_PLANAR | Planar Codec |
| `0x000B` | RDPGFX_CODECID_AVC420 | H.264 YUV420p |
| `0x000C` | RDPGFX_CODECID_ALPHA | Alpha Codec |
| `0x000E` | RDPGFX_CODECID_AVC444 | H.264 YUV444 |
| `0x000F` | RDPGFX_CODECID_AVC444V2 | H.264 YUV444v2 |

### 13.5 SOLID_FILL

**SOLID_FILL_PDU**（0x0004）：`surfaceId(2)` + `fillPixel(4)` + `fillRectCount(2)` + `fillRects[]`。用于纯色填充矩形（如窗口背景），比编码位图高效。

### 13.6 SURFACE_TO_SURFACE / CACHE

**SURFACE_TO_SURFACE_PDU**（0x0005）：`surfaceIdSrc(2)` + `surfaceIdDst(2)` + `rectSrc(8)` + `destPtsCount(2)` + `destPts[]`。Surface 间拷贝。

**SURFACE_TO_CACHE_PDU**（0x0006）：`surfaceId(2)` + `cacheKey(8)` + `cacheSlot(2)` + `rectSrc(8)`。把 Surface 内容存入缓存槽。

**CACHE_TO_SURFACE_PDU**（0x0007）：`cacheSlot(2)` + `surfaceId(2)` + `destPtsCount(2)` + `destPts[]`。从缓存恢复到 Surface。

**EVICT_CACHE_ENTRY_PDU**（0x0008）：`cacheSlot(2)`。驱逐缓存条目。

### 13.7 CREATE / DELETE_SURFACE

**CREATE_SURFACE_PDU**（0x0009）：`surfaceId(2)` + `width(2)` + `height(2)` + `pixelFormat(1)`。

**DELETE_SURFACE_PDU**（0x000A）：`surfaceId(2)`。

`surfaceId` 是连接内唯一标识；`pixelFormat` 是 RDPGFX 像素格式（`PIXEL_FORMAT_XRGB_8888 0x20` / `PIXEL_FORMAT_ARGB_8888 0x21`，1 字节）。

### 13.8 MAP_SURFACE_TO_OUTPUT / WINDOW / SCALED

**MAP_SURFACE_TO_OUTPUT_PDU**（0x000F）：`surfaceId(2)` + `reserved(2)` + `outputOriginX(4)` + `outputOriginY(4)`。把 Surface 映射到桌面输出（全屏/多显示器）。

**MAP_SURFACE_TO_WINDOW_PDU**（0x0015）：`surfaceId(2)` + `windowId(8)` + `mappedWidth(4)` + `mappedHeight(4)`。把 Surface 映射到本地窗口（RemoteApp）。

**MAP_SURFACE_TO_SCALED_OUTPUT_PDU**（0x0017）：`surfaceId(2)` + `reserved(2)` + `outputOriginX(4)` + `outputOriginY(4)` + `targetWidth(4)` + `targetHeight(4)`。

**MAP_SURFACE_TO_SCALED_WINDOW_PDU**（0x0018）：`surfaceId(2)` + `windowId(8)` + `mappedWidth(4)` + `mappedHeight(4)` + `targetWidth(4)` + `targetHeight(4)`。

### 13.9 START / END_FRAME 与 FRAME_ACKNOWLEDGE

**START_FRAME_PDU**（0x000B）：`timestamp(4)` + `frameId(4)`。标记一帧开始。

**END_FRAME_PDU**（0x000C）：`frameId(4)`。标记一帧结束。

**FRAME_ACKNOWLEDGE_PDU**（0x000D）：`queueDepth(4)` + `frameId(4)` + `totalFramesDecoded(4)`。客户端回报"我处理完第 N 帧"，服务器据此调整发送速率（QoE）。`queueDepth = 0xFFFFFFFF` 表示暂停帧确认。

**QOE_FRAME_ACKNOWLEDGE_PDU**（0x0016）：`frameId(4)` + `timestamp(4)` + `timeDiffSE(2)` + `timeDiffEDR(2)`。更精细的 QoE 度量。

### 13.10 RESET_GRAPHICS

**RESET_GRAPHICS_PDU**（0x000E）：`width(4)` + `height(4)` + `monitorCount(4)` + `monitorDefArray[]`。服务器重置整个图形管线（如分辨率改变、会话重连）。客户端收到后 MUST 清所有 Surface 与缓存。

### 13.11 CACHE_IMPORT_OFFER / REPLY

**CACHE_IMPORT_OFFER_PDU**（0x0010）：`cacheEntriesCount(2)` + `cacheEntries[]`（每条 `cacheKey(8)` + `bitmapLength(4)`）。服务器提供缓存内容（跨会话持久缓存）。

**CACHE_IMPORT_REPLY_PDU**（0x0011）：`importedEntriesCount(2)` + `cacheSlots[]`。客户端确认接收哪些缓存条目。

### 13.12 RDPGFX 能力交换与帧时序

```mermaid
sequenceDiagram
    participant C as 客户端
    participant S as 服务器
    Note over C,S: drdynvc 通道 "Microsoft::Windows::RDS::Graphics" 创建完成
    C->>S: CAPS_ADVERTISE(VERSION8, THINCLIENT)
    S-->>C: CAPS_CONFIRM(VERSION8)
    Note over C,S: 能力协商完成
    C->>S: CREATE_SURFACE(surfaceId=1, 1920x1080)
    S-->>C: MAP_SURFACE_TO_OUTPUT(surfaceId=1, 0,0)
    loop 每帧
        S->>C: START_FRAME(frameId=N)
        S->>C: SOLID_FILL(surfaceId=1, ...)
        S->>C: WIRE_TO_SURFACE_1(codecId=CAVIDEO, ...)
        S->>C: END_FRAME(frameId=N)
        C->>S: FRAME_ACKNOWLEDGE(frameId=N, queueDepth)
    end
    Note over C,S: 分辨率改变
    S->>C: RESET_GRAPHICS(2560x1440)
    C->>S: CREATE_SURFACE(surfaceId=2, 2560x1440)
    S-->>C: MAP_SURFACE_TO_OUTPUT(surfaceId=2, 0,0)
```

**图 11 解读**：RDPGFX 的时序分三段。①能力交换：客户端广告版本，服务器确认一个版本；②Surface 管理：创建 Surface → 映射到输出/窗口 → 进入帧循环；③帧循环：START_FRAME → 若干图形命令（SOLID_FILL/WIRE_TO_SURFACE/SURFACE_TO_SURFACE）→ END_FRAME → FRAME_ACKNOWLEDGE。分辨率改变时服务器发 RESET_GRAPHICS，客户端重建所有 Surface。FRAME_ACKNOWLEDGE 是 QoE 的核心，服务器据此自适应调整编码质量与发送速率。

---

## 14. RemoteFX 编解码（[MS-RDPRFX]）

RemoteFX 是 RDP 8.0 的"高级"编解码器，走 RDPGFX 的 `WIRE_TO_SURFACE_1/2`，内部用 `codecId = RDPGFX_CODECID_CAVIDEO (0x0003)`（v2  Progressive 用 `RDPGFX_CODECID_CAPROGRESSIVE 0x0009`）。它的核心是**分块 + DWT + 量化 + 熵编码**，对图像/视频内容压缩率显著优于 NSCodec。

### 14.1 消息块结构

RemoteFX 编码流由 **TS_RFX_BLOCKT** 组成（[MS-RDPRFX] §2.2.2.1）：`blockType(2)` + `blockLen(4)` + `blockData`。`blockType` 取值：

| 值 | 名称 | 说明 |
|---|---|---|
| 0xCCC0 | WBT_SYNC | 同步字 |
| 0xCCC1 | WBT_CODEC_VERSIONS | 编解码器版本 |
| 0xCCC2 | WBT_CHANNELS | 通道参数 |
| 0xCCC3 | WBT_CONTEXT | 上下文（tile 大小等） |
| 0xCCC4 | WBT_FRAME_BEGIN | 帧开始 |
| 0xCCC5 | WBT_FRAME_END | 帧结束 |
| 0xCCC6 | WBT_REGION | 区域（含若干 rect） |
| 0xCCC7 | WBT_EXTENSION | 扩展（含 TILESET） |
| 0xCAC3 | CBT_TILE | 单个 tile |

**WBT_SYNC** 的 `blockData`：`magic(4) = 0xCACCACCA`（`WF_MAGIC`）+ `version(2) = 0x0100`（`WF_VERSION_1_0`）。`TS_RFX_SYNC` 必须是编码流的第一个消息。

**WBT_CONTEXT** 的 `blockData`：`ctxId(1)` + `tileSize(2)`（MUST = 0x0040 = 64×64）+ `properties(2)`。

**WBT_REGION** 的 `blockData`：`codecId(1)` + `channelId(1)` + `regionFlags(1)` + `numRects(2)` + `rects[]`（每个 `TS_RFX_RECT` 8 字节）+ `regionType(2) = 0xCAC1` + `numTilesets(2)`。

**WBT_EXTENSION**（TILESET，[MS-RDPRFX] §2.2.2.1.2/§2.2.2.3.4）：`codecId(1)` + `channelId(1)` + `subtype(2) = 0xCAC2` + `idx(2)` + `properties(2)` + `numQuant(1)` + `tileSize(1)` + `numTiles(2)` + `tilesDataSize(4)` + `quantVals[]` + `tilesData`。

### 14.2 分块（Tiling）

RemoteFX 把帧分成 64×64 的 tile。每个 tile 独立编码：先做 DWT（离散小波变换），再量化，最后用 RLGR 熵编码。tile 是并行友好的基本单元。

### 14.3 DWT（离散小波变换）

RemoteFX 用 **5/3 小波基**（[MS-RDPRFX] §3.1.8.1.4，`CLW_XFORM_DWT_53_A = 0x1`，基于提升的 5/3 LeGall DWT）。对每个 tile 的每个颜色平面（Y/Cb/Cr）做**三级** DWT，每级产生 4 个子带（LL/LH/HL/HH），三级共 10 个子带。边界用镜像延拓。DWT 把图像能量集中到低频子带，高频子带接近零，便于量化压缩。

### 14.4 量化（Quantization）

量化表 `TS_RFX_CODEC_QUANT`（5 字节）为 10 个子带（LL3/LH3/HL3/HH3/LH2/HL2/HH2/LH1/HL1/HH1）各提供 1 个 **4-bit 量化因子**（取值 6..15）。量化步长随子带频率增加而增大（高频子带量化更粗），利用人眼对高频不敏感的特性。

### 14.5 YCbCr 色彩空间

RemoteFX 把 RGB 转换到 **YCbCr**（[MS-RDPRFX] §3.1.8.1.2，`COL_CONV_ICT = 0x1`），再做 4:2:0 色度子采样（Cb/Cr 分辨率减半）。YCbCr 把亮度与色度分离，色度子采样利用人眼对色度分辨率不敏感的特性。

### 14.6 RLGR 熵编码

**RLGR**（Run-Length + Golomb-Rice，[MS-RDPRFX] §3.1.8.1.7）是 RemoteFX 的熵编码器。它在两种模式间切换：

- **Run-Length 模式**（`k != 0`）：对连续的零行程编码。
- **Golomb-Rice 模式**（`k == 0`）：对非零符号用 Golomb-Rice 编码。

`k` 参数（`kp`）根据符号分布自适应调整：零符号后 `kp` 上升（`kUqGr = 3`），非零符号后 `kp` 下降（`kDqGr = 3`）；Run-Length 模式下零行程后 `kp` 上升（`kUpGr = 4`），非零符号后下降（`kDnGr = 6`）。`kp` 上限 `kKpMax = 80`。

位流是 **MSB-first**（最高位先传），与常规字节序相反。

### 14.7 解码流程

```mermaid
flowchart TB
    IN["WIRE_TO_SURFACE_1 PDU"] --> DEC["RemoteFX 解码器"]
    DEC --> SY["WBT_SYNC 同步"]
    SY --> CT["WBT_CONTEXT 取 tileSize"]
    CT --> RG["WBT_REGION 遍历 rect"]
    RG --> TS["WBT_EXTENSION 取 TILESET"]
    TS --> QT["读量化表 quantVals"]
    QT --> TL["遍历 CBT_TILE"]
    TL --> DW["逆 DWT（5/3 提升小波）"]
    DW --> IQ["反量化"]
    IQ --> CC["YCbCr → RGB"]
    CC --> SP["写回 Surface 对应 rect"]
    SP --> OUT["RDPGFX SURFACE_TO_SURFACE / CACHE"]
```

**图 12 解读**：RemoteFX 解码是"块解析 → tile 遍历 → 逆变换"三层。外层按 `TS_RFX_BLOCKT` 顺序解析消息块；中层在 TILESET 里遍历每个 tile；内层对每个 tile 做逆 DWT → 反量化 → YCbCr→RGB 转换，写回 Surface。RLGR 熵解码在 tile 数据解析的最内层。整个流程是"频率域 → 空间域"的逆变换链。

---

## 15. 多传输与 UDP（[MS-RDPEUDP]）

RDP 8.0 引入多传输（Multitransport），允许在 TCP 之外用 UDP 承载 RDP 流量，提升高延迟/丢包网络下的体验。

### 15.1 传输类型

| 传输 | 规范 | 特点 |
|---|---|---|
| TCP | [MS-RDPBCGR] | 可靠、有序、默认 |
| UDP | [MS-RDPEUDP] | 低延迟、可丢包、需 FEC |
| UDP-FECR | [MS-RDPEUDP] | UDP + 前向纠错（可靠模式） |
| UDP-FECL | [MS-RDPEUDP] | UDP + 低延迟模式（尽力而为） |

### 15.2 Multitransport Bootstrapping

服务器在 `TS_UD_SC_MULTITRANSPORT` 里宣告支持的传输类型（`flags`：`0x01` UDPFECR、`0x04` UDPFECL、`0x100` UDP_PREFERRED、`0x200` SOFTSYNC_TCP_TO_UDP）。客户端在 `TS_UD_CS_MULTITRANSPORT` 里宣告自己的支持。

### 15.3 UDP 传输模式

**UDP-FECR**（Reliable）：用前向纠错（FEC）保证可靠性，丢包后可通过 FEC 恢复，不需要重传。适合对延迟敏感但可容忍少量丢包。

**UDP-FECL**（Lossy）：尽力而为模式，丢包直接丢弃，不重传。适合对延迟极敏感、内容可容忍损失（如实时视频）。

### 15.4 Soft-Sync

`SOFTSYNC_TCP_TO_UDP (0x200)` 允许服务器在 TCP 与 UDP 间平滑切换。drdynvc 的 `DYNVC_SOFT_SYNC_REQUEST/RESPONSE` PDU 用于协调切换时机（[MS-RDPEDYC] §2.2.5）。

---

## 16. RTSC 实现索引与规范对照

本仓库 RTSC（mstsc 逆向重写，`F:\rtsc`）是上述协议的参考实现。以下索引把规范章节映射到代码位置，作为佐证（**规范优先于实现**，代码与规范冲突时以规范为准）。

### 16.1 协议分层索引

| 协议层 | 规范 | RTSC 实现位置 |
|---|---|---|
| TPKT | [T123] §8 | `src/proto/tpkt.cpp` |
| X.224 | [X224] §13 | `src/proto/x224.cpp` |
| RDP_NEG | [MS-RDPBCGR] §2.2.1.1/§2.2.1.2 | `src/proto/rdp_neg.cpp` |
| 连接初始化 | [MS-RDPBCGR] §2.2.1.1 | `src/proto/connection_initiation.cpp` |
| MCS 连接 | [MS-RDPBCGR] §2.2.1.3/§2.2.1.4 | `src/proto/mcs.cpp` |
| MCS 域 | [MS-RDPBCGR] §2.2.1.5–§2.2.1.9 | `src/proto/mcs_domain.cpp` |
| GCC/BER | [T.124]/[T.125] | `src/proto/ber.cpp` |
| 连接状态机 | [MS-RDPBCGR] §3.2.5.3 | `src/proto/connect_machine.cpp` |
| 会话设置 | [MS-RDPBCGR] §3.2.5.3 | `src/proto/session_setup.cpp` |
| 安全层 | [MS-RDPBCGR] §5.3/§5.4 | `src/security/`、`src/credssp/`、`src/crypto/` |
| CredSSP | [MS-CSSP] | `src/credssp/` |
| 许可 | [MS-RDPELE] | `src/proto/licensing.cpp`、`src/proto/licensing_machine.cpp` |
| 能力交换 | [MS-RDPBCGR] §2.2.7 | `src/proto/capabilities.cpp` |
| 最终化 | [MS-RDPBCGR] §2.2.1.14–§2.2.1.22 | `src/proto/finalization.cpp` |
| Fast-Path 输出 | [MS-RDPBCGR] §2.2.9.1.2 | `src/proto/output.cpp` |
| Fast-Path 输入 | [MS-RDPBCGR] §2.2.8.1.2 | `src/proto/input.cpp` |
| 位图解码 | [MS-RDPBCGR] §2.2.9.1.1.3.1.2 | `src/proto/bitmap.cpp` |
| RDP6 Planar | [MS-RDPEGDI] §2.2.2.5 | `src/proto/rdp6.cpp` |
| NSCodec | [MS-RDPNSC] | `src/proto/nsc.cpp` |
| 绘制订单 | [MS-RDPEGDI] §2.2.2.2 | `src/proto/orders.cpp`、`src/render/orders_apply.cpp`、`src/render/order_engine.cpp` |
| 次级订单 | [MS-RDPEGDI] §2.2.2.2.1.2 | `src/proto/secondary.cpp` |
| ROP3 | [MS-RDPBCGR] §2.2.7.1.3.1.5.1 | `src/proto/rop.cpp` |
| Surface 命令 | [MS-RDPBCGR] §2.2.9.2 | `src/proto/surface.cpp` |
| 虚拟通道分帧 | [MS-RDPBCGR] §2.2.6.1 | `src/proto/channel.cpp` |
| cliprdr | [MS-RDPECLIP] | `src/proto/cliprdr.cpp`、`src/channel/cliprdr_client.cpp` |
| rdpdr | [MS-RDPEFS] | `src/proto/rdpdr.cpp`、`src/channel/rdpdr_client.cpp` |
| rdpsnd | [MS-RDPEA] | `src/proto/rdpsnd.cpp`、`src/channel/rdpsnd_client.cpp` |
| rail | [MS-RDPERP] | `src/proto/rail.cpp`、`src/channel/rail_client.cpp` |
| rdpusb | [MS-RDPEUSB] | `src/proto/rdpusb.cpp`、`src/channel/rdpusb_client.cpp` |
| drdynvc | [MS-RDPEDYC] | `src/proto/drdynvc.cpp`、`src/channel/drdynvc_client.cpp` |
| RDPGFX | [MS-RDPEGFX] | `src/proto/rdpgfx.cpp`、`src/channel/rdpgfx_client.cpp` |
| RemoteFX | [MS-RDPRFX] | `src/proto/rfx.cpp`、`rfx_dwt.cpp`、`rfx_quant.cpp`、`rfx_rlgr.cpp`、`rfx_tile.cpp` |
| RDP8 Bulk | [MS-RDPEGFX] §3.1.9.1 | `src/proto/bulk.cpp` |
| 多显示器 | [MS-RDPEDISP] | `src/proto/display_control.cpp`、`src/channel/display_control_client.cpp` |
| 智能卡 | [MS-RDPESC] | `src/proto/smartcard.cpp` |
| 图形管线 | — | `src/client/graphics.cpp` |
| 渲染/重采样 | — | `src/client/resample.cpp` |

### 16.2 规范文档索引（本仓库 `docs/spec/`）

| 文档 | 覆盖内容 |
|---|---|
| `connection-initiation.md` | TPKT/X.224/RDP_NEG 逐字段 |
| `mcs-connect.md` | MCS Connect Initial/Response + GCC |
| `mcs-domain.md` | Erect Domain/Attach User/Channel Join/Send Data/DPUM |
| `security-layer.md` | TLS + CredSSP/NTLM |
| `licensing.md` | [MS-RDPELE] 全部许可消息 |
| `capabilities.md` | Demand Active/Confirm Active + 全部 Capability Set |
| `bitmap-evidence.md` | 位图编解码路径取证 |
| `orders-cache.md` | 次级订单与缓存 |
| `input-evidence.md` | 输入事件取证 |
| `drdynvc-evidence.md` | drdynvc 证据 |
| `rdpsnd-evidence.md` | 音频通道证据 |
| `rdpdr-evidence.md` | 设备重定向证据 |
| `cliprdr-evidence.md` | 剪贴板证据 |
| `gateway-evidence.md` | 网关（RDGateway）证据 |

---

## 17. 常见陷阱清单

按出现频率排序，这些是实现 RDP 时最容易踩的坑：

1. **PER 长度决定因子**（X.691 §10.9.3）：`127 < n < 16384` 用 2 字节形式，首字节 `0x80..0xBF`；`n ≥ 16384` 用分片形式 `0xC0..0xFF`。写成 `82 01 2A`（3 字节 BER 风格）是语义错误。RDP 的 Send Data MUST ≤ 16383 字节。

2. **BER vs PER 分界**：Connect Initial/Response 用 BER（definite length），**所有后续 Domain MCSPDU 用 PER aligned**。用错编码规则会全盘解析失败。

3. **UserId 偏移**：`UserId`（DynamicChannelId 1001..65535）的 PER 编码值是 `id − 1001`；`ChannelId`（0..65535）的编码值就是原值。两者都是 2 字节，从长度上看不出差别。

4. **`orderLength` 的 +13**：Secondary order 的实际长度 = `orderLength + 13`（历史原因）。忘记加 13 会错位整个订单流。

5. **`ERROR_ALERT(0x07, 0x02)` 是成功**：`dwErrorCode = STATUS_VALID_CLIENT (0x07)` + `dwStateTransition = ST_NO_TRANSITION (0x02)` 表示许可阶段成功结束，不是失败。

6. **位域图"位 0 在左"**：[MS-RDPBCGR] 的位域图首列是位 0（LSB），不是 MSB。用 `0xC4` 的官方 dump 可证。

7. **Fast-Path 头长度**：`fpInputHeader`/`fpOutputHeader` 的 `length` 字段是 1 或 2 字节，取决于 `flags`；`numEvents`/`numUpdates` 是 4 bit（最多 15 个）。

8. **bottom-up 位图**：未压缩位图的行是自底向上，每行 4 字节对齐。忘记翻转或忘记 padding 会花屏。

9. **`DYNVC_CAPS` 无 ChannelId**：能力交换 PDU 的 `Pad`+`Version` 不是 ChannelId，按通用 PDU 解析会错位。

10. **EUAR 是裸 4 字节**：Early User Authorization Result PDU 不带 TPKT/X.224/MCS 头，读取器必须在该窗口切换到"读 4 字节"模式。

11. **TLS 帧打包**：Microsoft 服务器要求客户端把 `ClientKeyExchange`+`ChangeCipherSpec`+`Finished` 合并到同一帧发送。

12. **CredSSP pubKeyAuth 版本分叉**：v2/3/4 加密 SubjectPublicKey 原文，v5/6 加密 SHA-256 绑定哈希。算法用错会认证失败。

13. **MOUSEX 按钮位**：MOUSEX 的 `pointerFlags` 是 `PTRXFLAGS`（X1/X2 = 0x0001/0x0002），不是 PTRFLAGS（BUTTON1/2 = 0x1000/0x2000）。

14. **滚轮负数**：滚轮的负数是 9 位旋转字段内的符号位，不是独立的 `PTRFLAGS_WHEEL_NEGATIVE` 标志。

15. **扫描码来源**：键盘事件的 `keyCode` 来自 `lParam bits16..23`（扫描码），不是 `wParam`（虚拟键码）。IME 激活时 `wParam` 可能是 `VK_PROCESSKEY (0xE5)`。

16. **`SEC_LICENSE_ENCRYPT_CS` 与 `SEC_LICENSE_ENCRYPT_SC` 数值相同**（都是 `0x0200`），区别只在方向。

17. **`TS_UD_CS_CORE` 链式依赖**：从 `postBeta2ColorDepth` 起，若某字段缺失则其后所有字段 MUST NOT 出现。解析器必须按链式依赖处理，不能按固定偏移读。

18. **`lengthCapability` 含 4 字节头**：Capability Set 的 `lengthCapability` 包含自身的 4 字节头，不是载荷长度。

19. **`DYNVC_DATA_FIRST_COMPRESSED` 的 Len 字段**：`Len` 选 1/2/4 字节，`Len=3` 非法；`Length` 是消息未压缩总长。

20. **RemoteFX RLGR 位流是 MSB-first**：与常规字节序相反，位读取器必须按 MSB-first 实现。

---

## 18. 参考规范

### 18.1 Microsoft Open Specifications

| 规范 | 全称 | 覆盖内容 |
|---|---|---|
| [MS-RDPBCGR] | Remote Desktop Protocol: Basic Connectivity and Graphics Remoting | 核心协议（连接、MCS、安全、能力、Fast-Path、图形） |
| [MS-RDPELE] | Remote Desktop Protocol: Licensing Extension | 许可阶段 |
| [MS-RDPEGFX] | Remote Desktop Protocol: Graphics Pipeline Extension | RDPGFX DVC、RemoteFX over DVC、RDP8 Bulk 压缩 |
| [MS-RDPRFX] | Remote Desktop Protocol: RemoteFX Codec | RemoteFX 编解码（DWT/量化/RLGR/YCbCr） |
| [MS-RDPEDYC] | Remote Desktop Protocol: Dynamic Virtual Channel Extension | drdynvc 动态虚拟通道 |
| [MS-RDPERP] | Remote Desktop Protocol: Remote Applications and Virtualization Extension | RAIL/RemoteApp |
| [MS-RDPECLIP] | Remote Desktop Protocol: Clipboard Virtual Channel Extension | cliprdr |
| [MS-RDPEFS] | Remote Desktop Protocol: File System Virtual Channel Extension | rdpdr 设备重定向 |
| [MS-RDPEA] | Remote Desktop Protocol: Audio Output Virtual Channel Extension | rdpsnd |
| [MS-RDPEUSB] | Remote Desktop Protocol: USB Virtual Channel Extension | rdpusb |
| [MS-RDPESC] | Remote Desktop Protocol: Smart Card Virtual Channel Extension | 智能卡 |
| [MS-RDPEUDP] | Remote Desktop Protocol: UDP Transport Extension | UDP 多传输 |
| [MS-RDPEGDI] | Remote Desktop Protocol: Graphics Device Interface Extension | 绘制订单、RDP6 Planar、MPPC |
| [MS-RDPNSC] | Remote Desktop Protocol: NSCodec Codec Extension | NSCodec |
| [MS-RDPEDISP] | Remote Desktop Protocol: Display Control Virtual Channel Extension | 多显示器 |
| [MS-CSSP] | Credential Security Support Provider | CredSSP/NLA |
| [MS-NLMP] | NT LAN Manager Authentication Protocol | NTLM/Kerberos |
| [MS-SPNG] | Simple and Protected GSS-API Negotiation Mechanism | SPNEGO |

### 18.2 ITU-T / IETF 规范

| 规范 | 覆盖内容 |
|---|---|
| [T.123] | TPKT 头（§8） |
| [X.224] | X.224 Class 0 TPDU（§13.3 CRQ/§13.4 CCF/§13.7 DT） |
| [T.124] | GCC Conference Create（§8.7/§9.5/§9.6） |
| [T.125] | MCS Connect/Domain（§7/§9/§11） |
| [X.690] | BER 编码规则 |
| [X.691] | PER 编码规则（§10.5 约束整数/§10.9 长度决定因子/§15 BIT STRING） |
| [RFC 4178] | SPNEGO |
| [RFC 3280] | X.509 SubjectPublicKeyInfo |
| [RFC 2119] | MUST/SHOULD/MAY 语义 |

---

> **写在最后**：RDP 是一个"分层 + 状态机 + 能力协商"的复杂协议。实现时最可靠的路径是：①以官方规范为准逐字段实现；②用官方 annotated dump 做字节级回归；③用真实服务器做端到端联调；④对每个状态机做确定性单测。任何"看起来对"的实现，如果没有字节级证据或真机验证，都不应入库。

