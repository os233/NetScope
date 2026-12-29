# NetScope 开发计划（Phase 0 → MVP）

## 1. 背景与目标
用户场景：开启代理后，国内网页、游戏与开发服务变慢。NetScope 通过**只读系统快照 + 分路径主动探测**定位慢在哪一层（DNS、ICMP、TCP、TLS/HTTP、代理链路），不修改任何系统网络配置，不是 VPN/代理客户端。

## 2. 环境盘点结果（2026-12-28）
| 项目 | 实测结果 |
| --- | --- |
| 目标目录 `D:\project\NetScope` | 不存在，已新建；未覆盖其他项目 |
| AGENTS.md | 仓库与父目录均无，已新建本项目约束 |
| MSVC | 14.44.35207（VS2022 BuildTools，x64） |
| Windows SDK | 10.0.26100.0（winsock2.h / iphlpapi / winhttp / schannel） |
| CMake / CTest / Ninja / Git | 4.4.1 / 4.4.1 / 1.13.2 / 2.45.1 |
| Qt6 Widgets | 初盘未安装；2026-12-28 经用户授权后以 aqt 安装 Qt 6.8.3 (`win64_msvc2022_64`) 至项目内 `.qt/`，不修改系统 PATH；GUI 已编译并实机验证 |
| libcurl 开发包 | **未安装**（系统 `curl.exe` 8.23.0 仅作对照工具，不作为依赖） |

首版按约定先实施可编译、可测试的 C++20 CLI 核心 + 离线模拟服务；Qt6 Widgets GUI 作为可选目标，在 `find_package(Qt6 COMPONENTS Widgets)` 命中时构建。经用户明确授权后补充安装本地 Qt6 并完成 GUI 实机验证，未修改系统网络配置或全局 PATH。

## 3. 依赖与许可证
| 依赖 | 用途 | 许可证 / 来源 |
| --- | --- | --- |
| Windows SDK：Winsock2 / Iphlpapi | DNS、TCP、ICMP、网络接口与路由只读快照 | 微软 Windows OS 组件（专有，随系统提供，不分发） |
| Windows SDK：WinHTTP / Winsock2 / Schannel | 直连 HTTP(S) 探测（WinHTTP NO_PROXY）；显式 HTTP 代理与 SOCKS5 走 Winsock + Schannel，默认系统证书链校验 | 同上 |
| Windows SDK：Schannel / Crypt32 | SOCKS5 隧道内 HTTPS 的 TLS 与证书链校验 | 同上 |
| Qt6 Widgets（已用于 GUI，本地 .qt/） | GUI 表格、趋势图、深浅色主题 | LGPL-3.0-only / GPL-3.0（Qt 官方，aqt 获取的官方二进制） |
| 测试 | 自研离线回环模拟服务，无第三方测试框架 | MIT（本项目） |

项目自身许可证：MIT（见 `LICENSE`）。依赖最少化，无 vcpkg/Conan 强制要求。

## 4. 架构分层
```
src/core        纯标准库：Result/Error、CancellationToken、TaskScheduler(有限并发)、
                Target/ProbeConfig/ProbeResult、Statistics、Engine 编排
src/platform    Win32 只读快照（网卡/IPv4/IPv6/默认路由/DNS/系统代理，敏感字段脱敏）；
                DnsWin32 / IcmpWin32 / TcpWin32 / WinHttpAdapter(仅直连 NO_PROXY) /
                HttpProxyAdapter(显式 HTTP 代理)/ Socks5Adapter(RFC1928 CONNECT + TLS)
src/storage     本地 NDJSON 历史、CSV/JSON 用户主动导出
src/cli         命令行前端（默认离线模拟；公网需 --allow-public-net）
src/gui         Qt6 Widgets 可选前端（表格、趋势图、主题、导出；已实机验证）
tests           单元测试 + 离线回环模拟服务（不依赖公网）
```

核心与 UI 完全解耦：`netscope_core` 不 include 任何 Qt 头文件，探测结果通过值类型与回调/未来对象交付。

## 5. 分阶段实施
- **Phase 0（文档与工程骨架）**：本计划、`AGENTS.md`、架构与验收标准、CMake 骨架、Git 初始化。
- **Phase 1（核心与 Win32 探测）**：错误类型、取消令牌、有限并发调度、只读快照与脱敏、DNS/ICMP/TCP/WinHTTP/SOCKS5 探测、统计与导出。
- **Phase 2（CLI 与离线模拟测试）**：`netscope-cli` 子命令、离线 mock 服务（回环 TCP/HTTP/拒绝/黑洞/失败代理/伪造证书）、ctest 与静态检查。
- **Phase 3（可选 Qt GUI，已完成）**：本地安装 Qt 6.8.3 后在 `find_package(Qt6)` 命中时构建；实时表格、累计样本 p50/p95 趋势图、深浅色主题、路径对比、主动导出；已实机验证（仅本机回环直连路径）。
- **Phase 4（验收交付）**：Debug/Release 构建与 ctest 真实退出码、README（中文安装/隐私/局限/截图）、剩余风险清单。
- **Phase 5（交互与性能，已完成）**　更新[五页界面与动效](design/gui-motion.md)，优化[取消、统计与本地历史](design/backend-flow.md)。[验收记录](acceptance.md) 第 I 至 K 节分别列出离屏检查、后端性能对照与 Windows 桌面复测。

## 6. 明确非目标
不做代理/VPN、端口扫描、抓包、流量劫持、系统配置修改、内存读写、凭据持久化、云端上传、自动定时探测；不承诺公网测速数值或上线时间。
