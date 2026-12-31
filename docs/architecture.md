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
- `CancellationToken` 共享 C++20 停止状态，重复取消安全。调度器、采样间隔及异步 WinHTTP 回调使用可中断的条件变量；DNS/ICMP 使用 Windows 原生异步请求及有界事件等待。非阻塞 TCP 按剩余预算分片等待。应用层取消不等于 OS 内部工作已立即停止；待完成的请求保持资源有效，由一个可回收的工作线程释放。
- `TaskScheduler` 默认并发上限为 4，允许 1–16 个工作线程。每轮只按有效任务数和上限中的较小值建线程。工作线程中的异常通过等待方重新抛出。
- `Engine::run` 用提交序号跟踪完成情况。已运行的任务按完成顺序串行交付。取消后先等在途工作线程退出，再按原提交顺序给每个未开始的任务补一条 `Cancelled` 及对应回调。同一目标、同协议不同端口和完全重复的请求都各自计数。
- `IProbeBackend`：按 `ProbePathKind` 分发：
  - `Direct`：WinHTTP 显式 `WINHTTP_ACCESS_TYPE_NO_PROXY` / `WINHTTP_NO_PROXY_NAME`（禁用系统代理自动继承）+ Winsock TCP + 异步 ICMP + `GetAddrInfoExW`。
  - `HttpProxy`：自建 Winsock HTTP/1.1 代理客户端（不经过 WinHTTP，避免代理不可达时静默回退直连）；`http://` 使用 absolute-form GET，`https://` 使用 CONNECT 隧道 + Schannel TLS（强制系统证书链与主机名校验）后发送 GET；代理凭据仅在内存以 Basic 头发送。
  - `Socks5Proxy`：显式 `socks5://host:port`，RFC1928 CONNECT（域名交代理侧解析）；HTTP 走隧道内 HTTP/1.1，HTTPS 走 Schannel TLS 并强制系统证书链验证。
- 路径字段 `actual_path` 永远输出，任何失败都返回同一路径上的错误，**禁止静默回退**。

## 3. 探测流程（单目标单路径）
1. 本地 DNS 阶段只处理实际连接端点。IP 字面量直接解析。允许使用主机名时，使用 `GetAddrInfoExW`，记录首地址与首个 IPv4 地址。超时或取消时请求系统取消，保留可能仍被 OS 写回的参数与缓冲直至完成信号。显式代理路径只在本地处理代理端点，目标由代理侧解析。
2. 直连 ICMP 使用首个 IPv4 地址。默认发送 5 次 `IcmpSendEcho2`，间隔 100 ms，单次 OS 请求超时参数最多 1000 ms，应用通过事件分片等待及取消令牌响应停止，对尚未完成的请求保留缓冲与句柄。仅 IPv6 或仅要求代理转发 ICMP 时返回 `Unsupported`。没有回复时保留发送数和原始状态，后续成功的 TCP 或 HTTP 仍有独立判定。
3. TCP 连接阶段复用第一步的首地址，非阻塞 `connect` 后同时监视 `select` 的可写和异常集合，取 `SO_ERROR` 区分连接失败和预算耗尽。代理路径连接代理主机。
4. `HTTP(S)`：默认请求目标 URL（或 `/`），超时内取响应状态行，记录完整响应头耗时/总耗时（兼容字段 http_ttfb_ms，不等待正文）；证书验证保持默认开启，绝不设置忽略证书错误标志。
5. 判定 ICMP 被禁 vs 网络不通（直连路径，`icmp_interpretation`）：
   - `icmp_ok`：ICMP 有回复
   - `icmp_unreachable_reply (...)`：收到目的不可达 / TTL 超时 ICMP 回复，路由不可达
   - `icmp_timeout_tcp_reachable (...)`：ICMP 超时但 TCP 可达（ICMP 被过滤，非网络断开）
   - `icmp_timeout_tcp_unknown (...)`：ICMP 与 TCP 均失败，无法区分过滤与不可达
   - 代理路径标注 `not_applicable (ICMP does not traverse HTTP/SOCKS5 proxy)`。

## 4. 统计与样本不足
- CLI 默认统计最近 60 秒，GUI 默认 5 分钟。按目标、协议和脱敏后的实际路径分组。时间下界包含在内，允许最多 1 秒的正向时钟偏差。混合分组的总览只汇总成功与失败计数、成功率和错误分布。
- 每组只对成功且有耗时的样本排序一次，同时求 p50 和 p95。少于 3 个有效延迟时显示未知。RTT 按输入顺序累加相邻差的绝对值。趋势图最多保留 200 条会话结果，按时间稳定排序，每个前缀在同一有序数组中插入新值。

## 5. 只读快照与脱敏
- `GetAdaptersAddresses` 提供接口、单播地址、DNS 后缀和 DNS 服务器信息。`GetIpForwardTable2` 提供默认路由。系统代理来自只读的 `Internet Settings` 注册表项。
- 快照中的代理凭据会被遮盖，MAC 只保留前三字节。GUI 展示和复制摘要时继续遮盖地址。CLI 本机诊断输出可包含本机地址。
- 不写注册表、不调用任何修改型 Win32 API。

## 6. TUN 与系统代理边界
- 直连仅表示**本进程未指定代理**，不能绕过系统路由表或全局 TUN；工具在快照里展示默认路由与适配器，并在报告中显式提示该局限。
- WinHTTP 直连显式清空代理集，避免继承 WinINET/系统代理造成「名为直连实为代理」的假象；若 OS 层 TUN 接管流量，探测结果反映的是 TUN 后的实际链路。

## 7. 存储与隐私
- 历史默认写入用户指定 `--data-dir` 或 `%LOCALAPPDATA%\NetScope\history.jsonl`（NDJSON，仅本机）。
- 读取时检查 UTF-8、字段类型、数值范围、时间和路径类型，兼容旧版的空数组 `null` 值。损坏记录跳过并计数。追加时先检查文件末尾，隔开未写完的末行。
- 一个读取者分批取行，每批最多 1024 行，累计到 2 MiB 后在下一行前换批。整行不会被分割。大批次最多再用一个线程解码，合并时保留文件顺序。列表只保留最后 300 条匹配记录和完整计数。统计、完整导出仍需在内存中保留相应范围的结果。
- CLI 的 `history --window SEC` 同时限制读取和导出，未提供时读取近 365 天。`--stats-window SEC` 只改变统计窗口。独立 `export --input FILE` 读取指定 NDJSON 的所有有效行。
- 仅按用户操作导出。GUI 和 CLI 先排除历史、输入和输出间的路径冲突。CSV 和 JSON 在目标目录内临时写入，成功关闭后才替换目标，正常返回时清理临时文件。导出需要该目录的创建和替换权限。未承诺突然断电后的磁盘持久性。

## 8. Qt 与后台任务

每个窗口使用一个串行后台队列负责本地快照和文件操作，结果通过 Qt 事件队列回到窗口线程。探测仍在单独的工作线程运行。历史读取、追加、导出和经确认的清空按入队顺序执行。离开历史页或再次刷新会取消旧请求，结果到达窗口时再检查一次令牌。搜索只筛选当前列表，历史导出重新读取最近 365 天的完整数据。关闭正在运行的窗口时先请求取消，收到本轮全部回调和写入结果后关闭。销毁时等待已提交的后台工作结束。

## 9. Qt 交互与绘制

导航、配色和图表选项统一响应 `QButtonGroup::idToggled` 的选中事件。鼠标、键盘和 Windows 辅助操作可以走同一条状态更新路径。同步另一个按钮组时使用 `QSignalBlocker` 限制重复通知，只有一次业务状态变更。

切页时，`TransitionLayer` 在捕获旧页前启动 `QElapsedTimer`。为每次绘制计算已经过去的时间，底层新页面仍接收输入和诊断结果。普通帧只更新折边扫过的区域，转场收尾时刷新整个区域。减弱动效、连续输入或调整窗口大小时可以直接结束转场并释放图像。详见[交互与动效](design/gui-motion.md)。
