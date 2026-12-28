# NetScope 验收标准

## A. 构建与静态检查（CI 必过，离线、不依赖公网）
| 项 | 验收条件 |
| --- | --- |
| CMake 配置 | Debug 与 Release 各自配置成功，无警告错误 |
| 构建 | MSVC x64 编译 `netscope_core`、`netscope_platform`、`netscope_storage`、`netscope_cli`、`netscope_unit_tests`、`netscope_mock_lib`，退出码 0 |
| CTest | 全部单元测试 + 离线模拟服务集成测试通过，退出码 0 |
| 静态检查 | MSVC `/W4 /WX` + 编译期 `analyze`（或 `/analyze`）在核心代码上无新增阻断告警，退出码记录 |
| GUI | 提供 Qt6 时构建 `netscope_gui`（`/W4 /WX` + `/analyze:quiet`）；未安装时目标自动跳过并明确输出原因，不作为 CI 失败项 |

## B. 功能验收（离线模拟服务，可自动化）
1. 只读快照：返回网卡、IPv4/IPv6、默认路由、DNS、系统代理；代理凭据与 MAC 脱敏；不包含任何写操作。
2. DNS 失败：返回 `DnsFailure` 与耗时，不崩溃、不静默改走其他路径。
3. 连接失败与超时：`classify_wsa_error(WSAECONNREFUSED)` 精确映射 `ConnectionRefused`；本机回环未监听端口在部分 Windows 环境丢弃 RST，集成测试接受 `ConnectionRefused`/`Timeout`/`Unreachable` 但要求探测失败且阶段错误明确；黑洞端口返回 `Timeout`，不超过设定超时 + 宽限。
4. 代理失败：显式 HTTP/SOCKS5 代理不可用时返回 `ProxyFailure`，结果中 `actual_path` 保持指定路径，绝不回退直连。
5. 取消：运行中取消在 ≤ 200ms 内结束全部任务，不悬挂、不访问已释放对象。
6. 有限并发：并发上限生效，同时活跃探测数不超过配置值。
7. 统计：成功率、p50/p95、丢包与抖动数值正确；样本 < 3 时 p50/p95 为「未知」/null。
8. 导出：CSV/JSON 结构合法，敏感凭据不出现在文件中；导出仅由用户命令触发。
9. TLS 证书验证：对自签名本地 HTTPS 模拟服务必须报 `TlsVerificationFailed`，禁止通过。

## C. 公网诊断（仅用户显式允许，低频，非 CI 断言）
- 用户传 `--allow-public-net` 后才允许解析/连接公网目标与显式 HTTP/SOCKS5 代理端点；默认目标与代理端点仅本机/私网回环，并在建连前核对实际解析地址。
- 报告必须显式标注探测路径、时间窗、样本数与局限（系统级 TUN 无法保证绕过）。
- 不以公网数值作为构建/测试通过条件。

## D. GUI v2 验收（Qt6 6.8.3 Widgets，实机已验证）
- 构建与测试：Debug / Release 全目标编译零告警（`artifacts/logs/build_debug.log`、`build_release.log`），CTest Debug/Release 均 6/6 通过（`ctest_debug.log`、`ctest_release.log`，含 `core.unit`、`session.unit`、`fixture.abc_stats`、`storage.unit`、`probes.offline`、`cli.offline_mock`）。
- 实机方式：`netscope_mock_harness.exe` 仅监听 `127.0.0.1`（8080/8081/18080/18082/11080/18081/18443），`netscope_gui.exe` 以 `NETSCOPE_DATA_DIR=artifacts\acceptance-data\gui-final` 隔离运行，通过窗口真实鼠标/控件操作驱动，结果见 `artifacts/acceptance-data/gui-final/gui_acceptance_report.json` 与可读截图 `artifacts/screenshots/`（19 项场景）。
- 输入校验（GUI 与 CLI 共用）：非法端口 `99999` 阻断、未勾选「允许公网」的 `example.com:80` 阻断、非法 URL `ftp://bad` 阻断、非法代理 `socks5://127.0.0.1:abc` 阻断，均有明确弹窗提示。
- 真实样本统计：连续 5 次直连 `127.0.0.1:8080` 后 KPI 为 `100.0% (5/5)`、`p50=3.0 ms`、`p95=12.6 ms`、丢包 `0.0%`、抖动 `0.0 ms`；成功率分子/分母、p50/p95、丢包与抖动均由实际样本计算，图表按目标 × 路径隔离且仅成功样本入曲线，失败样本保留在成功率分母与错误分布中。
- 显式路径与失败：HTTP 代理 `18080` 返回 207 成功；HTTP 代理 `18081` 与 SOCKS5 代理 `18081` 失败保留 `ProxyFailure` / `actual_path=http://127.0.0.1:18081 [proxy-side DNS]`，绝不静默回退直连；SOCKS5 `11080` 成功。
- 失败态：自签名 TLS `18443` 报 `TlsVerificationFailed (raw=12175)`；黑洞目标运行中取消显示「已取消」，`error_code=Cancelled`。保留测试域名的 DNS 失败态已按最终公网边界收紧：默认模式在 `scope` 阶段拒绝（见 E 节），不再进入 `dns` 阶段。
- 多目标与分组：2 目标 × 3 路径生成 24 条真实样本，路径对比视图显示 3 组独立分组卡片（direct / http_proxy / socks5_proxy，各自成功率与 p50/p95 独立计算）。
- 导出与持久化：GUI 文件对话框手动导出 CSV/JSON，`gui_export.json` 为 `count=2`、2 条 `direct` 真实样本；`history.jsonl` 累计 148 条记录，错误码 `error_code` / `error_stage` / `raw_code` / `error_message` / `actual_path` 完整保留。
- 布局与主题：1080p 浅色/深色、125% / 150% DPI、`1024×680` 紧凑可滚动布局均有实机截图核查，中文、输入框、KPI 数值与图表坐标轴无截断；窄窗口保留主题切换入口。
- 脱敏预览：`docs/assets/gui-preview.png` 已替换为真实 GUI v2 对比视图（仅回环 mock 目标，无真实网卡名、内网 IP 或代理凭据）；完整验收截图保留在 `artifacts/screenshots/`。
- **仍未实测（单列）**：公网目标实测未批准；ICMPv6；离线 DNS 失败由零网络调用的 `probe_dns` 保留域名模拟验证。

## E. c230a60 复核后实证缺陷回归（P1/P2）

先加失败断言（`core.unit`、`session.unit`、`fixture.abc_stats`、`storage.unit` 初次变红），再做最小修复，最终 Debug/Release 最新构建零告警、CTest 6/6 通过，全程 `127.0.0.1` 回环隔离、`public_net=false`。

| 缺陷 | 修复与断言 | 证据 |
| --- | --- | --- |
| P1① 公网许可仅覆盖目标 | `core::validate_network_scope` 对目标、HTTP/SOCKS5 代理端点与 URL 主机统一生效；`Validation.cpp` 严格 IPv4/IPv6 字面量解析（无前导零/简写、IPv4 映射与兼容地址），拒绝 `127.evil.com` 前缀伪装；GUI 与 CLI 共用 | `tests/test_core.cpp`、`tests/test_cli.cpp`（`refuses_public_proxy_endpoint_without_optin`）、GUI `R1-public-http-proxy`、`R2-prefix-lookalike` 弹窗断言 |
| P1② 同协议不同代理端点混统计 | `WindowStats::actual_path`、`ChartSeries::actual_path`；`compute_stats` 与 `SessionModel::summary/chart_series` 按目标 × 路径 × 脱敏实际路径身份 × 时间窗隔离；失败样本只入成功率分母与错误分布，不入 p50/p95 | 独立离线夹具 `tests/test_fixture_abc.cpp`（`fixture.abc_stats`）：同目标同 HTTPS 窗口 A=10/10@40ms、B=2/10@20ms+8 超时（含 9999ms 部分 TTFB）、C=0/10，断言成功率 100/20/0%、失败率 0/80/100%、B/C 样本不足 3 条 p50/p95 未知、不把 B 判为最优；端口切换 18083 与导出隔离；GUI `R3-proxy-endpoint-isolation` 验证 18080/18082 独立卡片 |
| P2③ 进度分母漂移与配置可变 | 新增 `RunProgress` 保存本轮计划/已完成计数，替代 `session_.results().size()`；`set_config_enabled(false)` 运行中禁用 7 个关键配置控件，结束后恢复 | `tests/test_session.cpp`（`run_progress_does_not_accumulate_across_runs`）、GUI `R4-progress-and-lock` |
| P2④ 历史写入失败被忽略、导出完整性 | `HistoryStore::append` 返回错误时弹一次模态提示 + 非刷屏内联提示，保留当前结果可导出；CSV 增补 `raw_code` 列 | `tests/test_storage.cpp`（`history_append_failure_preserves_exportable_result`，将 `history.jsonl` 变为目录模拟不可写）、`artifacts/acceptance-data/regression-unwritable/unwritable_history_report.json` + `fallback.csv/json` + `R7-unwritable-history.png`；GUI `R5-mixed-export` 混合成功/失败 `json_count=10`、`csv_lines=11`，`error_stage`/`raw_code`/`actual_path` 完整且脱敏 |
| 小窗/150% DPI 截断 | `TrendChart` 图例与 X 轴标签使用 `elidedText` + 边界 `qBound` + tooltip；目标下拉 `AdjustToMinimumContentsLengthWithIcon` + tooltip，未重做布局 | GUI `R6-small-window`、`artifacts/screenshots/regression/R6-small-window.png` |

GUI 回归报告：`artifacts/acceptance-data/regression/gui_regression_report.json`（6 项、4 张截图）；完整截图目录 `artifacts/screenshots/regression/`；构建与测试日志 `artifacts/logs/build_debug.log`、`build_release.log`、`ctest_debug.log`、`ctest_release.log`。

**最终公网边界加固（`6f4efb6` 后，仅此一轮）**：复核发现 `DnsWin32.cpp` 对 `.invalid` / `.test` 直接放行并跳过解析，且同步 `getaddrinfo` 不受超时/取消约束；被 hosts/解析器覆盖或二次解析时可能越界。按「统一只使用经校验并固定的私网地址」最小修复：默认关闭公网时 `is_local_or_private` / `resolved_addresses_are_private` 改为纯地址判断，仅接受严格私网 IP 字面量（含 IPv4 映射），拒绝 `localhost` 与所有主机名；`ProbeBackendWin32` 对目标、显式代理与 URL 主机执行同一门禁，所有阶段复用同一固定字面量，不再有二次解析；范围门禁不调用 `getaddrinfo`。RFC 2606 保留域名仅用于 `probe_dns` 的零网络调用 DNS 失败模拟（`DnsFailure`，不改显式公网允许模式、不绕过 TLS）。先加失败断言（`core.unit`、`probes.offline` 变红：`mock-dns-fail.invalid` 与 `localhost` 被误判为私网、`probes.dns_failure_offline` 旧路径），再修复；新增 `tests/test_probes.cpp`（`scope_pins_private_literals_and_rejects_reserved_names`，纯地址判断模拟保留域名映射公网/DNS 变化/超时，不动系统 hosts、不连公网），并在 `tests/test_session.cpp` 补「本轮 2/3 未完成（66% < 100）」断言。最终 Debug/Release 零告警、CTest 6/6 通过。

## F. 安全与隐私验收
- 源码 grep 确认无任何写注册表/写路由/改代理/抓包/端口扫描接口调用。
- 输出与导出中不含代理凭据；不发起任何数据上传请求。

## G. Astra Max 独立复审与收尾（2026-12-29）

基线：master@a59910c15f7c4c6138682c42a6faca8e15bfa859，修改开始前工作区干净。不覆盖原 Debug/Release GUI，使用 build/astramax-debug 与 build/astramax-release 两个独立构建目录，Qt6 6.8.3 / MSVC 19.44.35228，原用户历史不读、不迁移、不修改。

- 先增加最小回归断言，原实现的 core.unit 和 probes.offline 均失败（五个新增断言分别复现复合代理脱敏、407、SOCKS5 域名型 BND.ADDR、代理目标本地 DNS、取消状态错误）。修复后原断言全部通过。
- 使用共享 HTTP URL 解析；大小写不影响 TLS，query 保留，fragment 不发送，拒绝 URL 内嵌凭据。默认严格私网 IP 门禁不变。证书验证保持开启；回环 SOCKS5 + HTTPS 自签名证书明确拒绝。HTTP 状态 407 归为显式代理失败且保留状态；207/404/500 的可解析响应不等于业务健康，也不笼统定为代理失败。
- SOCKS5 IPv4、IPv6、域名三种合法 BND.ADDR 回包均离线通过；显式代理目标由代理解析、客户端仅解析代理端点。reserved .invalid 目标配回环假代理，仅作可控离线模拟，不启用实际公网请求。
- 三路 HTTP 响应头延迟口径一致（含连接/握手，不等待正文，兼容字段 http_ttfb_ms），正文延迟 700ms 的本地分离测试通过。取消在回环等待阶段三条路径均返回 Cancelled，测试断言取消后 <200ms 返回，服务端观察连接在后续 200ms 检查窗口内关闭。WinHTTP 改为异步请求，关闭并等待请求句柄结束，不再遗留 HTTP detached worker。
- 概览仅汇总成功率；跨目标/路径的延迟、丢包与抖动不混算；CLI 两种统计输出含 actual_path。短时图轴标签与实际坐标采用相同时间域，单点/极短跨度扩展至 1s，不伪造采样点。

实际命令（独立构建，未修改系统）：

    cmake -S . -B build/astramax-debug -G "Visual Studio 17 2022" -A x64 -DCMAKE_BUILD_TYPE=Debug -DCMAKE_PREFIX_PATH=.qt/6.8.3/msvc2022_64
    cmake --build build/astramax-debug --config Debug --parallel 3
    ctest --test-dir build/astramax-debug -C Debug --output-on-failure --timeout 35
    cmake -S . -B build/astramax-release -G "Visual Studio 17 2022" -A x64 -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=.qt/6.8.3/msvc2022_64
    cmake --build build/astramax-release --config Release --parallel 3
    ctest --test-dir build/astramax-release -C Release --output-on-failure --timeout 35

上述 configure/build 正式最终执行退出码均 0；Debug 6/6（42 个测试用例，6.47s）、Release 6/6（42 个测试用例，6.31s）。红测退出码 1，修正一处新测试命名空间后成功编译再执行红测。具体日志见本地 artifacts/acceptance-data/astramax/。

独立 GUI 实机 smoke：Debug GUI 窗口通过 UI Automation 按键与设置输入，回环 mock，三轮 × 三条路径 => 9/9 成功；200×6、207×3，存于隔离 data dir；观测响应头耗时 0.6506–20.9656ms；首页成功率 100%，四个跨组 KPI 各显示“未知 / 多组数据，请查看路径对比”。仅退出本次测试进程、未停止原 GUI 或操作原历史。非新一轮全 DPI 视觉截图验收。

**仍需如实保留限制**：系统同步 ICMP 单次 API 最长约 1s，公网显式允许时系统 DNS 解析调用仍可能后台完成，TCP 连接使用受外层超时约束的 DNS 结果但 OS resolver 本身未被取消。因未做全场景系统调用中止验证，不能宣称 B5 的所有任务 ≤200ms、全部系统工作立即停止。没有实测公网、ICMPv6、可信 HTTPS 成功路径或全 DPI GUI；继续保持真实验证门槛。

## H. 真实 HTTPS 代理路径实测与 TLS 发送回归（2026-12-29）

获得用户明确授权后，使用标准示例站点 `https://example.com/` 和当前本机回环代理，以低频、单并发、不写正式历史的方式测试。未修改系统代理、DNS、路由或凭据；直连仍不代表绕过系统级 TUN。

- 修复前：直连三轮 HTTP 200，显式 HTTP CONNECT 路径三轮均 HTTP 400；同一代理与目标的 curl 参照 CONNECT 200、最终 HTTP 200。定位共享 `SocketTls.hpp::tls_send` 未将 HTTP 请求复制到待加密数据缓冲区，且使用分配容量计算发送长度。
- 新增 `probes.tls_record_contains_request_plaintext`，修复前红测退出码 8、18 通过 1 失败；修复后将明文精确填入记录数据区，按 Schannel 返回的头/数据/尾的实际长度和指针拼接密文，无 TLS 证书验证降级，Debug 全 CTest 6/6（5.98s）。
- 独立 `build/httpsfix-release` 全目标构建成功，Release CTest 6/6（6.08s）。新测试与原测试均通过。既有运行中的 GUI 未被覆盖。
- 修复后 Debug 真实直连/HTTP 各 1/1 HTTP 200；Release 三轮直连、HTTP CONNECT、SOCKS5 共 9/9 HTTP 200。单次 HTTP 响应头耗时（ms）p50 分别约 253.07、298.35、306.49；仅这三个样本、同一目标、当时网络条件，不代表长期性能、全球 IP 纯净度或 TUN 之外直连。
- 没有新增真实站点名单、凭据或真实用户历史；仍未完整验证 ICMPv6、长时压力、多网络/所有 OS DNS/ICMP 取消场景。
