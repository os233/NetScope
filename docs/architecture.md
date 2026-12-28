# NetScope 架构说明

## 1. 总体结构
```
         +---------------------------+
         |  CLI / Qt GUI (可选)       |   仅负责展示与用户主动触发
         +-------------+-------------+
                       | ProbeTarget / ProbeConfig / ProbeResult
         +-------------v-------------+
         | netscope_core (C++20)     |   无平台头文件、无 Qt 依赖
         |  Engine / TaskScheduler / |
         |  CancellationToken /      |
         |  Statistics / Model       |
         +-------------+-------------+
                       | IProbeBackend
         +-------------v-------------+
         | netscope_platform (Win32) |
         |  Snapshot / Dns / Icmp /  |
         |  Tcp / WinHttp / HttpProxy|
         |  / Socks5 / SocketTls     |
         +-------------+-------------+
                       |
         +-------------v-------------+
         | netscope_storage          |   本地 NDJSON 历史 / CSV·JSON 导出
         +---------------------------+
```

## 2. 关键抽象（刻意保持精简）
- `Result<T>` / `ProbeError`：错误分类 `Timeout`、`DnsFailure`、`ConnectionRefused`、`Unreachable`、`ProxyFailure`、`TlsVerificationFailed`、`HttpError`、`Cancelled`、`Unsupported`、`InvalidArgument`、`Internal`。每条结果携带 `raw_code`（Win32/WSA/WinHTTP/Schannel 错误码）与 `stage` 便于排障。
- `CancellationToken`：`cancel()` 幂等；长操作按 ≤25–50ms 分片检查取消；`getaddrinfo` 与 WinHTTP 同步调用放入独立工作线程，超时/取消后不悬挂。
- `TaskScheduler`：固定上限并发（默认 4，可配置 1–16），所有探测经 `Engine::run` 统一入口投递。
- `IProbeBackend`：按 `ProbePathKind` 分发：
  - `Direct`：WinHTTP 显式 `WINHTTP_ACCESS_TYPE_NO_PROXY` / `WINHTTP_NO_PROXY_NAME`（禁用系统代理自动继承）+ Winsock TCP + ICMP + `getaddrinfo`。
  - `HttpProxy`：自建 Winsock HTTP/1.1 代理客户端（不经过 WinHTTP，避免代理不可达时静默回退直连）；`http://` 使用 absolute-form GET，`https://` 使用 CONNECT 隧道 + Schannel TLS（强制系统证书链与主机名校验）后发送 GET；代理凭据仅在内存以 Basic 头发送。
  - `Socks5Proxy`：显式 `socks5://host:port`，RFC1928 CONNECT（域名交代理侧解析）；HTTP 走隧道内 HTTP/1.1，HTTPS 走 Schannel TLS 并强制系统证书链验证。
- 路径字段 `actual_path` 永远输出，任何失败都返回同一路径上的错误，**禁止静默回退**。

## 3. 探测流程（单目标单路径）
1. `DNS`：本地 `getaddrinfo` 记录耗时与首地址（失败则直接返回 `DnsFailure`）；代理路径同时使用代理侧解析，报告中标注 `[proxy-side DNS]`。
2. `ICMP`（仅直连）：默认发 `samples`（默认 5）次 `IcmpSendEcho`，间隔 100ms，统计丢包、RTT 与抖动（相邻 RTT 差绝对值的均值）。
3. `TCP`：非阻塞 `connect` + `select`，检查取消，记录连接耗时；代理路径连接的是代理主机而非目标主机。
4. `HTTP(S)`：默认请求目标 URL（或 `/`），超时内取响应状态行，记录完整响应头耗时/总耗时（兼容字段 http_ttfb_ms，不等待正文）；证书验证保持默认开启，绝不设置忽略证书错误标志。
5. 判定 ICMP 被禁 vs 网络不通（直连路径，`icmp_interpretation`）：
   - `icmp_ok`：ICMP 有回复
   - `icmp_unreachable_reply (...)`：收到目的不可达 / TTL 超时 ICMP 回复，路由不可达
   - `icmp_timeout_tcp_reachable (...)`：ICMP 超时但 TCP 可达（ICMP 被过滤，非网络断开）
   - `icmp_timeout_tcp_unknown (...)`：ICMP 与 TCP 均失败，无法区分过滤与不可达
   - 代理路径标注 `not_applicable (ICMP does not traverse HTTP/SOCKS5 proxy)`。

## 4. 统计与样本不足
- 时间窗（默认 60s，可配置）内按目标+路径聚合：成功率、p50、p95、丢包率、抖动、错误分布。
- 成功样本 < 3 时 p50/p95 输出 `null`（UI 显示「未知」），成功率标注样本数 `n`；不虚构数值。

## 5. 只读快照与脱敏
- 数据源：`GetAdaptersAddresses`（接口/单播地址/网关）、`GetIpForwardTable2`（默认路由）、`GetDnsSettings`/注册表只读 `Internet Settings`（DNS 后缀、系统代理配置）。
- 脱敏：代理 URL 中 `user:pass` → `***:***`；MAC → `前3字节 OUI + **:**:**`；不读取/不展示代理密码或凭据；所有快照字段仅用于展示与诊断。
- 不写注册表、不调用任何修改型 Win32 API。

## 6. TUN 与系统代理边界
- 直连仅表示**本进程未指定代理**，不能绕过系统路由表或全局 TUN；工具在快照里展示默认路由与适配器，并在报告中显式提示该局限。
- WinHTTP 直连显式清空代理集，避免继承 WinINET/系统代理造成「名为直连实为代理」的假象；若 OS 层 TUN 接管流量，探测结果反映的是 TUN 后的实际链路。

## 7. 存储与隐私
- 历史默认写入用户指定 `--data-dir` 或 `%LOCALAPPDATA%\NetScope\history.jsonl`（NDJSON，仅本机）。
- CSV/JSON 导出仅由用户命令触发；不上传日志、IP 或代理凭据；凭据不进入任何持久化字段。
