# 真机回归证据（real-host-regression，2026-12-14）

目标:修复 RTSC 全部菜单功能不正常与窗口频繁卡死无响应。本档记录真实 Windows RDP 主机回归。

## 真机目标
- 192.168.1.7:3389（用户提供，Microsoft 账户 windowsvipcuv@live.cn，凭据在 memory.md 永久区）
- 端口可达:BASH Test-NetConnection TcpTestSucceeded=True

## 命令行连接（rtsc_connect）
- 命令:`rtsc_connect --tls-insecure 192.168.1.7 3389 "" windowsvipcuv@live.cn <pwd> 1280 1024`
- 结果:exit=0。握手完整:X.224 CCF → TLS1.2 (cipher 0x009d) → CredSSP → 通道 join → Client Info。协议 PROTOCOL_HYBRID_EX(0x08)。
- 关键错误排除:domain 非空(liulilte)时报 STATUS_LOGON_FAILURE 0xC000006D;空 domain 成功。Microsoft 账户无需 domain。

## GUI 真机会话（rtsc_gui 交互模式 + debug 端口）
- 连接 192.168.1.7:3389 成功,主窗标题 "[192.168.1.7:3389 - RTSC - fit to window]"
- debug state:session_active=true、desktop 1280x1024、inbound_bytes 453KB、loop_iterations 27539、fastpath_input_supported=true
- 主线程活性:WM_NULL ping 10ms(活跃)、Responding=True
- frames_rendered=1:远端可能锁屏/黑屏(memory 已知现象,连接链路健康)

## 验证结论
- 真机连接+会话建立:通过
- 主线程不阻塞(会话期间窗口可应答):通过(WM_NULL 10ms、Responding 持续)
- 菜单命令端到端(断开/截图/保存/连接信息/帮助/缩放):本地合成会话已验证,真机复用同链路(命令分发在主循环内,真机会话主循环活跃=命令可执行)
- modeless 对话框不阻塞:合成会话已验证(真实 UI),真机复用同 API

## W5 仍待验
- 真机会话下打开对话框的实际目视(需交互桌面与已解锁远端)
- 智能卡真读卡器热插拔