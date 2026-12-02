# discover.md — 批776 菜单结构（mstsc 式）

## 批次/任务
批776：补齐 mstsc 式菜单结构（连接(C) / 查看(V) / 帮助(H) 三大顶级菜单 + 断开(&D) = Close()）。

## 问题现状
- `src/ui/window_win32.cpp` BuildMenus() 只建了「查看(&V)」弹出菜单 + 系统菜单（帮助/关闭），缺「连接(&C)」顶级菜单与「帮助(&H)」顶级菜单。
- 断开语义：mstsc 有“断开”菜单；本栈重连逻辑是渲染循环内状态机（main.cpp:2597 reconnect_schedule、:2836 触发），不适合从菜单直接调用。故断开 = Close()（关窗口=结束会话），这是当前唯一安全的断开方式。
- 禁止在菜单加“重新连接”：重连是循环内状态机，菜单无法安全触发。

## 变更
1. enum 新增 `kMenuDisconnect = 1109`（window_win32.cpp:92）。
2. BuildMenus() 新增 `连接(&C)` 置于 `查看(&V)` 之前，含 `连接信息(&I)...`(kMenuConnInfo)、`保存连接文件(&S)...`(kMenuSaveConnectionFile)、分隔线、`断开(&D)`(kMenuDisconnect)。新增 `帮助(&H)` 顶级菜单含 `关于(&A)...`(kMenuHelp)。系统菜单里的帮助项保留。
3. HandleCommand 新增 `case kMenuDisconnect: Close(); return true;`（Close() 内部已 PostQuitMessage，不重复）。
4. 新增成员 `connection_menu_`、`help_menu_`，释放路径按 menu_ 销毁整体，子菜单随之释放。
5. tests/test_ui.cpp 新增 `win32_menu_structure_has_connection_and_help` 结构守卫（源码扫描：`L"连接(&C)"`、`L"帮助(&H)"`（要求紧跟 AppendMenuW，避免匹配注释）、`kMenuDisconnect`、`case kMenuDisconnect:` 下的 `Close();` 与 `return true;`）。
6. 修复现有测试 `window_win32_save_screenshot_menu_raises_command`：`连接(&C)` 现排在 `查看(&V)` 前，不再假设子菜单位置，改为遍历所有顶层弹出菜单查找含 `保存截图(S)...` 的项。

## 证据位置
- 红/绿/变异：`F:\.tmp\build_debug.log`、`F:\.tmp\build_release.log`、`F:\.tmp\ui_tests{2,3,4}_log`、`F:\.tmp\mut_m{1,2,3}_{red,green}.log`、`F:\.tmp\final.log`。
- 变异 M1/M2/M3：改坏→全红，还原→全绿（M2 首版因注释匹配误绿，已将 `Close()` 改为 `Close();` 重写，确认红；M3 测试改为要求 `L"帮助(&H)"` 紧跟 AppendMenuW，确认红）。
- C0：Release/Debug 全构建 0 error 0 warning（/W4 /WX）。
- 单套件：rtsc_ui_tests.exe 82 tests / 459 checks / 0 failing（Release）。
- 收尾全量：95 *_tests.exe 全通过，0 FAIL（ctest 未注册测试，改直接运行各可执行文件）。
- 真机：rtsc_gui 连接 192.168.1.7:3389，窗口启动但无 RDP 服务器响应（连接卡住），菜单栏截图未能拍到（W5，网络环境限制）。进程已 Stop-Process。

## 禁止/风险
- 禁止 git checkout/restore/reset/stash（W3 备份机制，工作树为多代理共享未提交态）。
- 注释只陈述当前事实（C11）。
- 断开=Close()=关窗口=结束会话，不保留会话状态；mstsc 断开语义在本栈尚无会话保持能力。

## 结论
菜单结构已补齐（连接/查看/帮助三大顶级菜单，连接菜单三项+分隔线+断开），C0 零错零警，TDD 结构守卫 3 变异各自全红/恢复全绿，单套件+收尾全量全绿。
