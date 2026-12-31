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

## I. NetScope 五页与动效（2026-12-29）

基线为 `main@cf00260`。本轮为当前会话分阶段自检，范围是 `src/gui`、`tests/test_gui.cpp` 和设计验收记录。保留现有 Qt 6.8.3 Widgets 与 MSVC x64，未引入第三方依赖。启动直接进入总览，入场可单击或按 Esc 跳过。未增加账号体系或回车快捷键。各动作和减弱动效行为见 [界面设计](design/gui-motion.md)。

### 构建和回归

在项目根目录执行以下命令。Qt、测试临时文件与数据目录均在项目内，环境变量只影响当前测试进程及子进程。

```powershell
$qt = Join-Path (Get-Location).Path '.qt\6.8.3\msvc2022_64'
$env:PATH = "$qt\bin;" + $env:PATH
$env:TEMP = Join-Path (Get-Location).Path 'artifacts\gui-motion\temp'
$env:TMP = $env:TEMP
$env:NETSCOPE_DATA_DIR = Join-Path (Get-Location).Path 'artifacts\gui-motion\data'
New-Item -ItemType Directory -Force -Path $env:TEMP, $env:NETSCOPE_DATA_DIR | Out-Null

cmake -S . -B build/release -G "Visual Studio 17 2022" -A x64 -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PREFIX_PATH=$qt"
cmake --build build/release --config Release --parallel 4
ctest --test-dir build/release -C Release --output-on-failure --timeout 45
cmake -S . -B build/debug -G "Visual Studio 17 2022" -A x64 -DCMAKE_BUILD_TYPE=Debug "-DCMAKE_PREFIX_PATH=$qt"
cmake --build build/debug --config Debug --parallel 3
ctest --test-dir build/debug -C Debug --output-on-failure --timeout 60
```

| 配置 | 配置、构建、CTest 退出码 | CTest | 既有用例 | 界面断言 | CTest 总时间 |
| --- | --- | --- | --- | --- | --- |
| 改造前 Release | 0 / 0 / 0 | 6/6 | 43/43 | 未加入 | 5.77 s |
| 最终 Release | 0 / 0 / 0 | 7/7 | 43/43 | 38/38 | 13.44 s |
| 最终 Debug | 0 / 0 / 0 | 7/7 | 43/43 | 38/38 | 17.83 s |
| 全新目录 Release | 0 / 0 / 0 | 7/7 | 43/43 | 38/38 | 13.42 s |

两种配置的最终构建均为零告警，Debug 包含 MSVC `/analyze:quiet`。另将上述 Release 命令的构建目录改为全新的 `build/gui-motion-check`，从配置开始完整复验。日志根目录为本机 `artifacts/gui-motion/`，包括 `base-release-*.log`、`debug-integration-configure.log`、`final-release-*.log`、`final-debug-*.log`、`clean-release-*.log` 和 `final-tests-summary.txt`。

先加断言复现了切换目标曲线未刷新、切换主题重建快照、复合代理地址脱敏不完整。随后复现了五位延迟值截断、空表残留半截表头、失败与取消误报样本不足、数据到达后状态卡跳动和主题短暂双选。对应失败轮次 CTest 退出码 8，日志见 `red-release-ctest.log`、`red-privacy-ctest.log`、`edge-red-ctest.log`、`geometry-red-ctest.log`、`exclusive-red-ctest.log`。最终原断言和新增断言均通过。

### 交互与显示

- GUI 测试与程序链接同一份 `netscope_widgets`。使用 Qt 的 `offscreen` 平台，启动前设置 Windows 字体目录并检查中文字符可用。测试数据放在各自创建的 `QTemporaryDir`。预览在显示窗口前替换两处网卡快照内容，只含示例地址、回环和测试目录。
- 运行 `gui.offline` 在 920×600、1024×680、1210×700、1280×720、1440×900 和 1920×1080 六种逻辑尺寸切换五页，反复跨过紧凑布局临界值。除可独立滚动的数据表外，未检出页面横向溢出。验证了切换主题和导航、打断动效、减弱动效、长地址、59999.9 ms 宽度和图表悬停恢复。
- 本地 HTTP 模拟服务连续 3/3 次返回 200，正确更新本轮计数、成功率与分位数。在回环等待中切到另一页并更换主题后取消，控件恢复可用，关闭历史写入时文件大小不变。另验证了公网默认关闭、无效输入、历史搜索命中 4/8 条、清空会话保留历史、确认删除时默认取消、历史写入故障只弹一次并保留两条结果。
- Release 在默认 100% 及额外 125%、150%、200% 离屏缩放各通过 38/38 条界面断言，退出码均为 0。100%、125%、150% 各渲染 24 张 PNG。复验命令示例如下。

```powershell
$gui = '.\build\release\src\gui\Release\netscope_gui_tests.exe'
foreach ($factor in @('1.25', '1.50', '2.00')) {
    $env:QT_SCALE_FACTOR = $factor
    & $gui
    if ($LASTEXITCODE -ne 0) { throw "GUI check failed at $factor" }
}
$env:QT_SCALE_FACTOR = '1'
$output = Join-Path (Get-Location).Path 'artifacts\gui-motion\final-release'
New-Item -ItemType Directory -Force -Path $output | Out-Null
& $gui --render $output
```

### 同条件主题切换对照

从 `cf00260` 提取基线到隔离目录，基线和现版分别链接同一份最小测试程序。Release、Qt 6.8.3、离屏 100%、1440×900、8 条模拟样本、两个目标。每轮启动新进程，用 `QElapsedTimer` 测量调用 `set_dark_theme` 到同步返回的时间，明暗交替 6 次，每次间隔 440 ms。共 4 轮，交替安排两版的先后顺序。逐次数据在 `final-paired/timings.csv`。

| 版本 | 计时完成 | 中位数 | 范围 | 每轮功能断言 |
| --- | --- | --- | --- | --- |
| cf00260 | 24/24 | 66.40 ms | 61.04–79.07 ms | 0/3，进程退出码 1 |
| 本轮最终版 | 24/24 | 19.81 ms | 14.99–27.29 ms | 3/3，进程退出码 0 |

基线未通过的三项断言要求隐藏复合代理地址、切换目标后重画曲线、切换主题时保留已有快照组件。两版均取得全部计时样本。最终版同步处理耗时中位数降低约 70%，未设性能达标阈值。计时不含后续 390 ms 镜像动画，无法推算桌面帧率或实际网络延迟。

### 本地证据与未覆盖项

- 打开 `artifacts/gui-motion/index.html` 可看视频、五页浅色与深色、紧凑布局和弹窗。静态核对 15/15 个选择组合及 57 张不同像素密度的预览图链接，另校验共 72 张 PNG 的文件头与尺寸。完整回读 `showcase/NetScope.mp4` 共 490 帧，1440×900、30 fps、约 16.3 秒，视频使用受控动画时钟。核对结果见 `showcase-frames.log`、`showcase-check.log`。这些本地证据位于 Git 忽略目录。
- 本轮没有操作 Windows 桌面、系统剪贴板或原生文件保存框，未测试多显示器跨屏、桌面合成帧率、真实公网、删除真实历史或浏览器实机回放。CSV/JSON 内容由存储与 CLI 离线用例覆盖，GUI 验证了导出菜单、可用状态及历史搜索范围。没有改动核心、平台、存储、CLI 或系统网络设置。

## J. 后端、历史与界面数据衔接（2026-12-29）

本轮基线为 `cf00260` 加第 I 节完成的 Qt 改动，独立副本在 `artifacts/backend-flow/baseline/`。设计、范围和取舍见 [后端优化设计](design/backend-flow.md)。由当前会话在本机分阶段自检。沿用原启动脚本、五页和八种动效，启动直接进入总览。保留本机／私网默认限制、显式代理隔离、证书校验和原 NDJSON 文件位置。

### 构建与功能回归

环境为 Windows x64、MSVC 14.44、CMake 4.4.1、Qt 6.8.3。所有测试使用项目内临时目录，联网部分只使用回环模拟服务。主要命令在仓库根目录执行。路径和临时环境变量只供当前测试进程使用。

```powershell
$qt = Join-Path (Get-Location).Path '.qt\6.8.3\msvc2022_64'
$evidence = Join-Path (Get-Location).Path 'artifacts\backend-flow'
$env:PATH = "$qt\bin;" + $env:PATH
$env:TEMP = $env:TMP = Join-Path $evidence 'temp'
$env:NETSCOPE_DATA_DIR = Join-Path $evidence 'data'
New-Item -ItemType Directory -Force -Path $env:TEMP,$env:NETSCOPE_DATA_DIR | Out-Null
cmake --build build/release --config Release --parallel 4
ctest --test-dir build/release -C Release --output-on-failure --timeout 60
cmake --build build/debug --config Debug --parallel 3
ctest --test-dir build/debug -C Debug --output-on-failure --timeout 100
cmake -S . -B build/backend-release-check -G "Visual Studio 17 2022" -A x64 -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PREFIX_PATH=$qt"
cmake --build build/backend-release-check --config Release --parallel 4
ctest --test-dir build/backend-release-check -C Release --output-on-failure --timeout 60
cmake -S . -B build/backend-core-check -G "Visual Studio 17 2022" -A x64 -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PREFIX_PATH=$qt" -DNETSCOPE_ENABLE_GUI=OFF
cmake --build build/backend-core-check --config Release --parallel 4
ctest --test-dir build/backend-core-check -C Release --output-on-failure --timeout 60
```

| 验证对象 | 构建 / CTest 退出码 | 测试组 | 业务用例 | Qt 离屏断言 | 日志前缀 |
| --- | --- | --- | --- | --- | --- |
| 改造前独立 Release | 0 / 0 | 7/7 | 43/43 | 38/38 | `base` |
| 启动脚本使用的 Release | 0 / 0 | 7/7 | 65/65 | 53/53 | `export-replace-green` |
| Debug 含 MSVC 静态分析 | 0 / 0 | 7/7 | 65/65 | 53/53 | `debug-final` |
| 全新 Release | 0 / 0 | 7/7 | 65/65 | 53/53 | `release-clean` |
| 全新 Release 关闭 GUI | 0 / 0 | 6/6 | 65/65 | 不适用 | `cli-clean` |

全新目录的配置命令均退出 0。构建日志未发现编译警告。Debug 配置的工程文件含 `Level4`、`TreatWarningAsError=true` 和 `/analyze:quiet`。最终业务用例按核心、会话、统计夹具、存储、平台、CLI 划分为 16、7、1、12、22、7 项。原始日志位于 `artifacts/backend-flow/`，按上表前缀接 `-build.log`、`-ctest.log` 和 `-results.log` 查阅。

### 先复现，再回归

| 阶段 | 失败证据（CTest 退出 8） | 复验结果 |
| --- | --- | --- |
| 任务与探测 | `cancel-red` 复现取消漏记、少回调、等待线程未被唤醒、代理仅选 ICMP 无明确错误，以及预取消时错误分类不正确 | `cancel-green` 通过。重复提交和不同代理端口各自交付一次，预先取消的 21 项全部回调，实际探测数为零 |
| 统计 | `stats-red` 复现时间相同的样本乱序和时间窗外不足 1 ms 的样本被计入 | `stats-green` 通过。对 200 条输入逐点核对稳定排序、p50/p95、时间和样本数 |
| JSON 和历史 | `storage-red`、`cli-red` 复现格式化 JSON、Unicode、非法数值、空数组、截断末行、命令参数和路径覆盖问题 | `storage-green`、`history-green`、`cli-green` 通过。另用 2,419 条有效数据和损坏行复验分批顺序、超长单行、末行无换行和 300 条保留上限 |
| 窗口 | `gui-data-red` 复现同步读取和失败状态缺失。首次 `gui-data-green` 仍有 1 项失败，缓存的行数早于本轮刷新返回。改为等本轮筛选数后，`gui-state-red` 还缺两项加载和失败的读屏说明 | `gui-state-green` 及后续全量回归通过。核对 462 条有效历史只展示 300 条，搜索不裁剪导出，关闭时 9 个相同任务各交付和落盘一次 |
| 文件与日期 | `edge-red` 复现部分 UTC 日期无法往返。`export-replace-red` 复现覆盖报告会连带修改其他硬链接 | `edge-green`、`export-replace-green` 通过。确认已有文件、目录和临时文件的状态。只在专属临时目录确认清空，并复验后续追加 |

GUI 以 `QT_QPA_PLATFORM=offscreen` 运行 `build/release/src/gui/Release/netscope_gui_tests.exe`。100%、125%、150%、175%、200% 每档 53/53，退出码均为 0。以 `--render` 保存 24 张模拟数据预览，检查总览、深色历史和紧凑历史页面。预览先等本机快照读取结束，再替换为演示组件，保存前核对组件未被再次替换。证据为 `integrated-scale-*.log`、`integrated-render.log` 和 `integrated-render/`。

另外复跑 41 次测试组，全部通过，3 条命令退出码均为 0。核心、会话、存储各复跑 10 次，平台与 CLI 各 4 次，Qt 3 次。见 `stress-model.log`、`stress-loopback.log` 和 `stress-ui.log`。

```powershell
ctest --test-dir build/release -C Release -R 'core.unit|session.unit|storage.unit' --repeat until-fail:10 --output-on-failure --timeout 60
ctest --test-dir build/release -C Release -R 'probes.offline|cli.offline_mock' --repeat until-fail:4 --output-on-failure --timeout 60
ctest --test-dir build/release -C Release -R 'gui.offline' --repeat until-fail:3 --output-on-failure --timeout 60
```

### 同条件性能对照

独立测试程序见 [tests/benchmark](../tests/benchmark/)。两版分别从各自源码构建相同的测试程序，在同一台机器上交替先后顺序，每轮启动新进程。每版 8/8 轮通过功能校验，退出码均为 0，环境故障和业务失败均为 0。未设性能阈值，达标率不适用。

```powershell
cmake -S tests/benchmark -B build/bench-base -G "Visual Studio 17 2022" -A x64 "-DCMAKE_PREFIX_PATH=$qt" "-DNETSCOPE_SOURCE_ROOT=$evidence/baseline"
cmake --build build/bench-base --target netscope_bench --config Release --parallel 4
cmake -S tests/benchmark -B build/bench-current -G "Visual Studio 17 2022" -A x64 "-DCMAKE_PREFIX_PATH=$qt" "-DNETSCOPE_SOURCE_ROOT=$((Get-Location).Path)"
cmake --build build/bench-current --target netscope_bench --config Release --parallel 4
& ./tests/benchmark/compare.ps1 -Pairs 8
```

固定 6,000 条模拟记录，12 组，5,400 次成功，600 次失败。每轮分组统计计 30 次的平均耗时。趋势图每轮计 250 次平均耗时，每次输入 200 条，检查 198 个有效点和末点数值。其他项目每轮各计一次。单位为毫秒，表中为各轮中位数，括号内为最小值至最大值。降幅按未四舍五入的中位数计算。

| 操作 | 改造前 | 改造后 | 中位数变化 |
| --- | --- | --- | --- |
| 历史页点击返回 | 106.34（103.69–109.60） | 3.66（2.48–6.62） | 降低 96.6% |
| 历史页显示并重绘 300 行 | 117.03（114.85–120.67） | 74.11（67.04–80.58） | 降低 36.7% |
| 读取历史 | 89.53（87.52–90.79） | 61.99（59.99–66.57） | 降低 30.8% |
| 分组统计 | 2.076（2.022–2.219） | 0.595（0.572–0.611） | 降低 71.3% |
| 生成趋势图数据 | 0.5670（0.5631–0.5818） | 0.0170（0.0160–0.0174） | 降低 97.0% |
| 导出 JSON | 204.04（200.85–219.18） | 57.06（53.94–62.48） | 降低 72.0% |
| 批量追加历史 | 111.85（108.19–116.21） | 50.37（48.30–52.28） | 降低 55.0% |
| 构造主窗口 | 69.97（67.08–73.58） | 60.52（59.58–64.16） | 降低 13.5% |

点击返回只含按钮的同步处理。列表就绪从同一次点击开始，包含一次事件循环、显示 300 行、确认 6,000 条总数和重绘表格视口。两版均以 1440×900、100% 缩放、减弱动效测量。窗口构造只计构造函数返回，异步的快照读取完成时间未计入。数据反映本地处理和离屏界面响应，无法据此推算公网速度或桌面帧率。

### 本机证据及边界

本地报告为 `artifacts/backend-flow/index.html`，逐轮原始数据为 `artifacts/backend-flow/pairs-20261229-085245-872/timings.csv`。同目录的 `fixture.txt` 可核对输入，`summary.txt` 可核对统计。预跑数据与正式 8 轮分开保存。源码基线、日志、输入文件和预览保存在 Git 忽略目录中。

本轮没有操作真实桌面、剪贴板和原生保存对话框，未访问公网或使用真实代理凭据，未改动用户真实历史或系统网络设置。GUI 导出从文件选择后的入口验证。没有模拟进程被强制终止、掉电、磁盘耗尽或多个程序同时改写同一历史文件。系统 DNS 解析可能在调用方返回后继续，ICMP 在途单次调用也可能等待其超时。

## K. Windows 桌面复测与最终构建（2026-12-29）

### 窗口与交互

在 Windows 11 上使用 ok-use 操作可见的 Release 窗口，独立数据目录只写入本机回环样本。首轮走查五个页面与八种动效，随后针对空状态提示裁切和辅助操作选中后内容未同步进行回归。

- 「路径对比」的空状态在 6 种窗口尺寸、浅色和深色下均完整居中，共 12/12 通过。
- 导航、主题、时间窗和 p50 / p95 的选中状态与内容保持一致。最终版本的 23/23 项窗口检查通过，覆盖辅助操作、连续切换、缩放打断、最大化、减弱动效及转场中收到新结果。实测折叠进行到约 198 ms 时新增一条本机结果，返回总览后仍能看到更新。

### 切页停顿

在同一台 2560 × 1600、165 Hz、150% 缩放的设备上，使用浅色主题、2265 × 1397 客户区与 10 条 HTTP 回环样本。用 ok-use 切换总览和路径对比，按 Windows Graphics Capture 的时间戳计算内容区域相邻两次可见变化之间的间隔。每次切换都检查目标页面。以下数值包括转场开始时的静止间隔，不能直接换算成应用帧率。

| Release 桌面样本 | 切页成功 | 可见变化间隔中位数（范围） | P95 | ≤ 33.3 ms | > 50 ms |
| --- | --- | --- | --- | --- | --- |
| 优化前 | 32/32 | 18.2 ms（12.1–72.7） | 36.4 ms | 459/485（94.6%） | 10/485 |
| 优化后，两轮合计 | 64/64 | 18.2 ms（12.1–30.3） | 24.2 ms | 930/930（100%） | 0/930 |

原先出现 54.5 ms 停顿的路径是通过辅助操作进入「路径对比」，再点击返回总览。单次切页的最大间隔在优化前为 54.5–72.7 ms，中位数 63.6 ms（8 次）。优化后 16 次的最大间隔均约 24.2 ms。以上为该设备上的实测范围，其他屏幕、窗口尺寸或负载下可能不同。

另用带临时计时标记的副本各检查 3 次。原先焦点边框先变化，随后两次绘制的折叠进度仍为零，下一次小幅移动又落在页边空白处。改为截取旧页前启动计时、按已用时间绘制折边并限制重绘范围后，首个可见折边出现时间的中位数从 74.1 ms 降到 16.5 ms。正式构建不含计时标记。离屏断言分别检查前进和返回方向在第一次定时回调前已有进度。

### 离线验证与提交前复核

| 验证 | 通过情况 | 退出码 |
| --- | --- | --- |
| 最终源代码 Release / Debug 构建与 CTest | 各 7/7 组，含每次 62 条 Qt 断言 | 均为 0 |
| Qt 离屏缩放 100%、125%、150%、175%、200% | 每档 62/62，共 310/310 | 均为 0 |
| 从 Git 暂存区导出源码，干净构建 Release，Qt 6.8.3 | 7/7 组，13.98 s | 配置、构建、测试均为 0 |
| 同批源码，关闭 GUI，干净构建 Release | 6/6 组，5.85 s | 配置、构建、测试均为 0 |
| README 回环示例，用独立目录执行 `probe`、`history` 和 `export` | 直连、HTTP 代理、SOCKS5 代理均成功。CSV 与 JSON 各 3 条，实际路径和成功状态一致 | 均为 0 |

两种干净构建按 [README](../README.md) 的 CMake 选项在独立目录执行。桌面测试与离屏断言分开统计。README 中的路径对比截图由 `netscope_gui_tests.exe --render` 使用模拟数据生成。此轮未进行公网探测，未改动用户历史或系统网络配置。原始录帧、调试日志与测试导出文件只保留在本地。

## L. DNS / ICMP 异步取消候选（2026-12-31）

以 9c97712 为基线在独立工作树开发。应用层改用 Windows 原生异步 DNS 与 ICMP 请求；取消、超时与原始错误码分别保留。取消后还未收到 OS 完成信号的请求保留必要的缓冲、事件及句柄；使用单个可停止并 join 的清理线程及时释放已完成请求，不依赖下一次探测。进程终止时不提前销毁尚可能被 OS 写回的缓冲。旧的 UI、公共接口、统计、TLS、显式代理及公网许可边界保持不变。

- MSVC x64 19.44.35228 / Windows SDK 10.0.26100.0；独立 CMake 配置，关闭 GUI。CodeBuddy 初始候选编译未经验证，独立复验发现并修复编译、链接及错误映射问题。
- 最终 Debug / Release 编译退出码 0；CTest 均 7/7，分别 8.25s / 6.72s。新增 cancel_async.offline 含 7 项通过（取消/超时、完成竞态、延迟回写资源回收、ICMP 统计和引擎模拟取消），原有回环集成测试仍通过。模拟在途取消的 200ms 断言通过。
- 真正 OS provider 的在途 DNS/ICMP 取消时间和取消后的系统内部工作结束时刻仍未实测；取消是 best effort，应用返回不等于 OS 立即停止。没有用模拟数据宣称真实全场景 B5 达标。GUI 本轮未构建/实机验证，无公网探测、系统设置修改或用户数据操作。

参考： [GetAddrInfoExCancel](https://learn.microsoft.com/en-us/windows/win32/api/ws2tcpip/nf-ws2tcpip-getaddrinfoexcancel)、[IcmpSendEcho2](https://learn.microsoft.com/en-us/windows/win32/api/icmpapi/nf-icmpapi-icmpsendecho2)、[IcmpParseReplies](https://learn.microsoft.com/en-us/windows/win32/api/icmpapi/nf-icmpapi-icmpparsereplies)。

合并前补充：使用现有 Qt 6.8.3 SDK 的 Release GUI 配置、构建及 CTest 全部退出 0；8/8 组通过（含 gui.offline，16.53s）。仅离屏检查，不宣称真实桌面交互或真实 OS 在途取消完成。
