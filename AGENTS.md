# AGENTS.md — NetScope 项目约束

## 身份与范围
- 本项目是独立的 Windows 原生只读网络诊断工具，用于排查「开启代理后国内网页、游戏、开发服务变慢」的原因。
- **不是 VPN/代理客户端**，不启动代理、不修改系统网络配置（路由表、DNS、代理设置、防火墙、hosts、注册表）。
- 仅操作 `D:\project\NetScope` 目录；不创建远端仓库、不推送、不发布、不安装系统软件、不改全局网络设置。

## 技术栈与工具链（2026-12-28 实测）
- C++20 / CMake ≥ 3.20 / MSVC 14.44.35207（VS2022 BuildTools）/ Windows SDK 10.0.26100.0 / Ninja 1.13.2 / CTest 4.4.1。
- Qt6 6.8.3 Widgets 已在项目 .qt/ 目录安装；NETSCOPE_ENABLE_GUI 默认开启，缺 Qt 时自动跳过；已有 GUI v2 实机离线验收，见 docs/acceptance.md；新修改仍须独立复验。
- 无第三方运行时依赖。网络栈使用 Windows 自带 WinHTTP、Winsock2、Iphlpapi、Schannel/Crypt32；授权为 Windows OS 组件（微软专有，随系统提供，不随项目分发）。

## 红线
1. **TLS 证书验证必须保持开启**：禁止设置 `SECURITY_FLAG_IGNORE_*`，禁止跳过 Schannel 证书链校验。
2. **禁止静默回退**：直连与用户显式指定的 HTTP/SOCKS5 代理各自独立执行，失败即报错误和路径标识，不得自动切换到其他路径。
3. **不声称直连绕过系统级 TUN**：系统路由/全局 TUN 可能接管所有出站流量；NetScope 只报告实际探测路径与只读路由快照，不做绕过声明。
4. **只读与最小权限**：仅做 DNS 查询、ICMP Echo、TCP Connect、HTTP GET 探测；不做端口扫描、抓包、流量劫持、内存读写或游戏文件修改。
5. **隐私**：不上传任何日志/IP/凭据；代理凭据只在内存中用于当前探测，不写日志、历史或导出文件；网卡 MAC 与代理凭据必须脱敏。
6. **真实网络**：默认只访问本机回环/离线模拟服务；访问公网目标需用户显式传 `--allow-public-net`，低频执行，CI 不得以公网结果作为断言。

## 工程约定
- 分层：`core`（类型/错误/取消/调度/统计）→ `platform`/`adapters`（Win32 与探测适配器）→ `storage`（本地历史/导出）→ `cli` / `gui`。UI 与核心解耦，核心不依赖 Qt。
- RAII 管理所有句柄（SOCKET、HANDLE、HINTERNET、IcmpHandle）；公共接口精简，错误用强类型 `ErrorCode` + `ProbeError`，可取消任务统一走 `CancellationToken`。
- 先写计划/架构/验收，再分阶段实现；每次改动必须运行构建与 ctest，记录真实退出码；GUI 实机测试与构建验证分开报告。
- 单元测试与离线模拟服务覆盖：超时、DNS 失败、连接拒绝、代理失败、取消、统计、CSV/JSON 导出。
