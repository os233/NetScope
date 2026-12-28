# NetScope

Windows 原生只读网络诊断工具，用于排查「开启代理后国内网页、游戏、开发服务变慢」的原因。

- **不是 VPN / 代理客户端**，不启动代理、不修改系统网络配置（路由表、DNS、代理设置、防火墙、hosts、注册表）。
- 仅做 DNS 查询、ICMP Echo、TCP Connect、HTTP(S) GET 主动探测与只读系统快照。
- C++20 + CMake + Windows SDK（Winsock2 / Iphlpapi / WinHTTP / Schannel）；Qt6 Widgets GUI 已启用并实机验证。

## 安装与构建（Windows 11 / MSVC x64）

前置：Visual Studio 2022 BuildTools（MSVC 14.44+，含 Windows SDK 10.0.26100+）、CMake ≥ 3.20、Git。无需 vcpkg 或第三方运行库。

```powershell
cd D:\project\NetScope
cmake -S . -B build\debug -G "Visual Studio 17 2022" -A x64 -DCMAKE_BUILD_TYPE=Debug
cmake --build build\debug --config Debug
ctest --test-dir build\debug -C Debug --output-on-failure

cmake -S . -B build\release -G "Visual Studio 17 2022" -A x64 -DCMAKE_BUILD_TYPE=Release
cmake --build build\release --config Release
ctest --test-dir build\release -C Release --output-on-failure
```

产物：`build\release\Release\netscope_cli.exe` 与 `build\release\src\gui\Release\netscope_gui.exe`。静态检查：Debug 配置默认启用 MSVC `/analyze:quiet`（可用 `-DNETSCOPE_ENABLE_ANALYZE=OFF` 关闭）。

**GUI 依赖**：Qt 6.8.3 Widgets（MSVC2022 x64，LGPL-3.0-only / GPL-3.0，通过 aqt 获取 Qt 官方二进制）已安装在项目内 `.qt\`，未写入系统 PATH。重新配置时加上 `-DCMAKE_PREFIX_PATH="D:\project\NetScope\.qt\6.8.3\msvc2022_64"` 即可启用 `netscope_gui`；双击或运行 `start-gui.ps1` 启动（脚本仅在当前进程临时注入 Qt 目录）。未安装 Qt6 时 GUI 目标自动跳过，CLI 与测试不受影响。

## 使用说明

```powershell
# 1) 只读系统快照（网卡 / IPv4·IPv6 / 默认路由 / DNS / 系统代理，MAC 与凭据脱敏）
netscope_cli.exe snapshot

# 2) 本机/离线探测（默认禁止公网目标）
netscope_cli.exe probe --target 127.0.0.1:8080 --url http://127.0.0.1:8080/health --samples 5

# 3) 同一目标对比直连与显式代理（明确标注实际路径，失败不静默回退）
netscope_cli.exe probe --target 127.0.0.1:8080 --url http://127.0.0.1:8080/health `
  --http-proxy http://127.0.0.1:7890 --socks5-proxy socks5://127.0.0.1:1080 `
  --timeout 3000 --samples 5 --concurrency 4 --export-csv result.csv --export-json result.json

# 4) 用户显式允许的低频公网诊断（默认少量国内/海外开发服务；可自定义 --target）
netscope_cli.exe probe --allow-public-net --json

# 5) 查看本地历史与主动导出（历史仅存本机 %LOCALAPPDATA%\NetScope\history.jsonl）
netscope_cli.exe history --window 60 --export-csv history.csv
netscope_cli.exe export --input "%LOCALAPPDATA%\NetScope\history.jsonl" --format json --output history.json
```

`Ctrl+C` 可取消正在运行的探测。样本 < 3 时 p50/p95 显示「未知」（JSON 为 `null`）。

### GUI 使用（Qt6 Widgets v2）

```powershell
.\start-gui.ps1
```

- 左侧导航：**总览 / 路径对比 / 系统快照 / 历史记录 / 设置与隐私**；右上角「开始诊断 / 取消诊断」为唯一主操作，深浅色切换位于侧栏底部。
- 配置区支持多目标（逗号或空格分隔）、HTTP(S) URL、直连 / HTTP 代理 / SOCKS5 代理多选、超时、ICMP 样本、并发与「允许公网（低频）」；与 CLI 共用 `core::parse_target_spec` / `validate_url` / `parse_proxy_spec` 校验，非法输入直接弹窗阻断，默认禁止公网目标，显式代理失败绝不静默回退直连。
- 首页展示连接状态卡与成功率（真实成功/总数分子分母）、延迟 p50、延迟 p95、丢包、抖动，以及按「目标 × 路径 × 脱敏实际代理节点」隔离的延迟趋势（含纵轴 ms、横轴真实数据时间窗、图例、空/加载/错误态；失败样本不混入延迟，样本 < 3 显示「未知」）。
- 「路径对比」提供更细的目标 × 路径 × 实际代理节点分组卡片，同协议不同代理端口独立统计；「系统快照」把网卡 / IPv4·IPv6 / 默认路由 / DNS / 系统代理渲染为脱敏卡片（IP 仅保留首段、MAC 仅保留 OUI、凭据移除），不再直接堆 JSON。
- 「详细结果与导出」独立区域提供 CSV / JSON 主动导出；本地历史写入失败时显示一次明确提示并保留当前结果可导出，不刷屏、不静默丢失。「历史记录」读取本地 NDJSON 历史并可导出/清空。可用环境变量 `NETSCOPE_DATA_DIR` 指定隔离数据目录（例如验收时指向 `artifacts\acceptance-data`）；默认位于 `%LOCALAPPDATA%\NetScope`。
- 公网门槛：GUI 与 CLI 对诊断目标、显式 HTTP/SOCKS5 代理端点及 URL 主机执行同一套纯地址判断；默认关闭公网时仅接受严格本机/私网 IP 字面量（回环、RFC1918、链路本地、IPv6 ULA、IPv4 映射地址；不接受 `localhost` 或任何主机名，避免 hosts/解析器覆盖或二次解析越界），所有探测阶段复用同一固定字面量，范围门禁不执行同步 `getaddrinfo`（不存在不受超时/取消约束的解析）。RFC 2606 保留域名在默认模式于 `scope` 阶段直接拒绝；`probe_dns` 提供零网络调用的无网络 DNS 失败模拟。显式 `--allow-public-net` / 勾选「允许公网（低频）」模式不变；TLS 证书与主机名验证不绕过。
- 响应式：宽窗口并排显示结果与快照，窄窗口/高 DPI 切换紧凑网格并允许滚动；支持 100% / 125% / 150% DPI 与深浅色一致主题。

### 本地隔离 mock 验收（不访问公网）

```powershell
# 终端 A：仅监听 127.0.0.1 的离线模拟服务
.\build\release\tests\Release\netscope_mock_harness.exe

# 终端 B：以隔离数据目录启动 GUI
$env:NETSCOPE_DATA_DIR = "D:\project\NetScope\artifacts\acceptance-data\gui-final"
.\start-gui.ps1
```

Mock 端口：`8080`（HTTP 200）、`8081`（HTTP 207 / 40ms）、`18080`（HTTP 代理 207）、`18082`（第二 HTTP 代理，验证同协议不同端点统计隔离）、`11080`（SOCKS5 代理）、`18081`（黑洞超时/取消）、`18443`（自签名 TLS）。验收记录见 `docs/acceptance.md`、`artifacts/acceptance-data/gui-final/gui_acceptance_report.json`，以及复核后回归证据 `artifacts/acceptance-data/regression/gui_regression_report.json` 与 `artifacts/acceptance-data/regression-unwritable/unwritable_history_report.json`（截图见 `artifacts/screenshots/regression/`）。

### 运行截图

![NetScope GUI v2 实机预览（脱敏）](docs/assets/gui-preview.png)

> GUI 图：Release 版 `netscope_gui.exe` 在「路径对比」视图的实机窗口，数据来自本机回环隔离 mock（`127.0.0.1:8080` 的 direct / HTTP 代理 / SOCKS5 代理真实样本），不含真实网卡名、内网 IP 或代理凭据。更多深浅色、失败态、小窗口与 DPI 截图见 `artifacts/screenshots/`。

![NetScope CLI 实机输出](docs/assets/cli-preview.svg)

> CLI 图：Release 版 `netscope_cli.exe` 在本机回环模拟服务上的实机终端输出（已脱敏）。

## 数据隐私

- 不上传任何网络日志、IP、代理凭据；无遥测、无外发通道。
- 代理凭据仅存在于当前进程内存，不写入历史、CSV 或 JSON；URL 凭据在快照与导出中统一脱敏；网卡 MAC 仅保留 OUI 前 3 字节。
- 不做端口扫描、抓包或流量劫持；TLS 证书验证默认开启，未设置任何忽略证书错误标志。

## 诊断局限

1. **直连不能绕过系统级 TUN / 路由表**：`direct` 仅表示本进程显式禁用 WinHTTP 代理继承（NO_PROXY）；若系统路由或全局 TUN 接管全部出站流量，探测结果反映的是 TUN 后的真实链路，工具不会声称绕过。
2. **ICMP 被禁 ≠ 网络不通**：ICMP 超时而 TCP 可达时标注 `icmp_timeout_tcp_reachable`；ICMP 目的不可达/TTL 超时标注路由不可达；两者皆超时时保留「无法区分」。
3. **代理路径差异**：HTTP 代理由独立 Winsock 客户端实现（`http://` 用 absolute-form GET，`https://` 用 CONNECT 隧道 + Schannel TLS），不经过 WinHTTP 的代理回退机制；SOCKS5 使用 RFC1928 CONNECT（主机名走远端 DNS 即 socks5h 语义；默认私网模式传入已校验 IP 字面量，代理端不再解析域名）并支持隧道内 TLS 证书验证；ICMP 不经过代理。
4. **样本与时间窗**：单次探测存在抖动，p50/p95 需要至少 3 个成功样本；真实网络结论请以多次低频测量为准，不以公网单次结果作断言。
5. **当前未实测**：ICMPv6（IPv6 目标可探测 TCP/HTTP）；公网目标实测尚未批准，GUI 与 CLI 默认仅接受严格私网 IP 字面量，保留测试域名在 `scope` 阶段被拒绝，离线 DNS 失败由零网络调用的 `probe_dns` 模拟（`DnsFailure`），不以公网请求作为验收条件。

## 文档

- [开发计划](docs/development-plan.md) · [架构说明](docs/architecture.md) · [验收标准](docs/acceptance.md) · [项目约束](AGENTS.md)

### 指标口径与显式代理
- HTTP 延迟为从发起本次 HTTP 请求（含本次连接、代理握手及 TLS）到完整响应头可读的耗时，不等待正文；兼容 JSON 字段仍为 http_ttfb_ms。HTTP 404/500 表示收到 HTTP 响应，不代表业务健康；明确 HTTP 代理 407 拒绝计为失败。
- 代理路径仅本机解析代理端点，目标交由显式代理解析；默认严格私网 IP 门禁不变。URL 的查询参数用于本次请求，片段不发送，不保存目标 URL。
- 概览总成功率汇总全部探测；延迟和 ICMP 指标只在同一目标 × 实际路径分组内计算，不跨组混算，多组请看路径对比。
