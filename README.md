# NetScope

NetScope 是 Windows 上的只读网络诊断工具。遇到网页、游戏或开发服务变慢时，可以对同一目标比较直连、HTTP 代理和 SOCKS5 代理的成功率与延迟，再结合系统快照查看默认路由、DNS 和代理设置。

默认仅接受本机或私网 IP。程序按需发起 DNS 查询、ICMP Echo、TCP 连接和 HTTP(S) GET，不启动代理，不修改系统网络配置。支持 Qt 6 桌面端和命令行。

![NetScope 路径对比页，展示直连、HTTP 代理和 SOCKS5 代理三组延迟趋势与分组指标](docs/assets/gui-preview.png)

*图为 Release 版界面用离线样本渲染的示例。每条路径有 24 个样本，数值仅用于演示。*

## 构建与启动

在 Windows 上安装 Visual Studio 2022 Build Tools 的 C++ 工具链、Windows SDK 和 CMake 3.20 或更高版本。以下命令在仓库根目录用 PowerShell 执行。实测环境为 Windows 11 x64、MSVC 14.44、Windows SDK 10.0.26100 和 Qt 6.8.3 Widgets。

### 桌面端与命令行

将 `$qt` 指向本机 Qt 的 MSVC x64 安装目录。仓库不包含 Qt 二进制文件。配置输出应包含 `NetScope GUI: enabled`。如果 CMake 找不到 Qt，会跳过桌面端目标。

```powershell
$qt = Join-Path $PWD '.qt\6.8.3\msvc2022_64'
cmake -S . -B build\release -G "Visual Studio 17 2022" -A x64 `
  -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PREFIX_PATH=$qt"
cmake --build build\release --config Release --parallel 4
ctest --test-dir build\release -C Release --output-on-failure
$env:PATH = "$qt\bin;" + $env:PATH
.\start-gui.ps1
```

使用上面的项目内 Qt 目录时，`start-gui.ps1` 会自动将 Qt 的 `bin` 加入当前进程的 `PATH`，可省略设置 `$env:PATH` 的那一行。桌面程序位于 `build\release\src\gui\Release\netscope_gui.exe`。Debug 构建与 MSVC 静态分析的命令见[验收记录](docs/acceptance.md)。

### 仅构建命令行

```powershell
cmake -S . -B build\cli -G "Visual Studio 17 2022" -A x64 -DNETSCOPE_ENABLE_GUI=OFF
cmake --build build\cli --config Release --parallel 4
ctest --test-dir build\cli -C Release --output-on-failure
```

## 桌面端使用

启动即进入总览，单击或按 Esc 可以跳过入场动画。输入目标和可选的 HTTP(S) 地址，在「更多配置」中选择路径、超时、ICMP 样本数与并发上限，然后点击「开始诊断」。多个目标用逗号或空格分隔，URL 按目标顺序填写。

| 页面 | 常用操作 |
| --- | --- |
| 总览 | 查看任务进度、成功率和延迟趋势。右上角可取消诊断或导出本次会话。「清空结果」仅影响本次会话。 |
| 路径对比 | 按目标、协议和实际代理端点查看曲线与明细。切换时间窗或 p50 / p95 会同步更新总览。 |
| 系统快照 | 查看网卡、地址、默认路由、DNS 与系统代理的脱敏摘要。切换外观会复用已采集的快照。 |
| 历史记录 | 后台读取本地记录。列表和搜索限最近 300 条，导出覆盖近 365 天的全部有效记录，不受搜索词影响。 |
| 设置与隐私 | 切换浅色和深色，控制公网许可与历史写入。清空本地历史需单独确认。 |

启动时跟随 Windows 动画偏好。在「设置与隐私 → 外观与动效」打开「减弱动效」，可在本次会话中关闭转场、粒子和回弹，同时保留进度与结果提示。详见[交互动效说明](docs/design/gui-motion.md)。

## 用本机样本试跑

在第一个 PowerShell 窗口启动仓库自带的模拟服务。看到 `MOCK_READY` 后保持窗口打开，完成试跑后按回车退出。

```powershell
.\build\release\tests\Release\netscope_mock_harness.exe
```

在第二个窗口进入仓库根目录。下面的示例把数据写到独立目录，使用直连和两个本机模拟代理。若只构建了命令行，将两个窗口中 `build\release` 换成 `build\cli`。

```powershell
$cli = '.\build\release\Release\netscope_cli.exe'
$env:NETSCOPE_DATA_DIR = Join-Path $PWD 'artifacts\demo'
New-Item -ItemType Directory -Force -Path $env:NETSCOPE_DATA_DIR | Out-Null

& $cli probe --target 127.0.0.1:8080 --url http://127.0.0.1:8080/health `
  --http-proxy http://127.0.0.1:18080 --socks5-proxy socks5://127.0.0.1:11080 `
  --timeout 3000 --samples 5 --concurrency 4

& $cli history --window 60 --export-csv "$env:NETSCOPE_DATA_DIR\recent.csv"
& $cli export --input "$env:NETSCOPE_DATA_DIR\history.jsonl" `
  --format json --output "$env:NETSCOPE_DATA_DIR\history.json"
```

在同一窗口运行 `.\start-gui.ps1` 即可查看隔离历史。模拟服务还提供延迟响应（8081）、另一个 HTTP 代理（18082）、超时（18081）和自签名 TLS（18443）。关闭这个 PowerShell 窗口后，目录设置不会影响下次启动。

### 命令行速查

| 命令或选项 | 用途 |
| --- | --- |
| `snapshot` | 读取本机网卡、路由、DNS 和代理设置。命令行输出可能含本机地址，分享前请检查。 |
| `probe` | 直连默认启用。可重复指定 `--target`、`--http-proxy` 和 `--socks5-proxy`。`--samples` 控制 ICMP 次数。Ctrl+C 请求取消，已完成结果保留，重复目标的任务独立计数。 |
| `--no-history` | 本轮探测不写入历史。`--export-csv` 和 `--export-json` 可分别指定导出文件。 |
| `history` | 默认读取近 365 天。`--window SEC` 限制读取和导出范围，`--stats-window SEC` 只调整统计窗口。 |
| `export` | 从指定的 NDJSON 文件转换全部有效记录，支持 `--format csv` 和 `--format json`。输入、历史和输出文件须避免相互覆盖。 |

![NetScope CLI 回环模拟服务输出，已脱敏](docs/assets/cli-preview.svg)

## 数据与网络边界

- 本地历史默认保存在 `%LOCALAPPDATA%\NetScope\history.jsonl`。可用 `NETSCOPE_DATA_DIR` 指定数据目录，命令行可用 `--data-dir` 覆盖。读写错误会单独提示，历史写入失败时仍可导出当前会话。
- 不上传日志，无遥测。代理凭据只用于当前探测，不写入历史、CSV 或 JSON。网卡 MAC 只保留前三字节。导出文件可包含诊断目标与实际路径，分享前请检查。
- 默认模式对目标、URL 主机和显式代理端点使用相同的地址检查。请用 `127.0.0.1` 等 IP 字面量，`localhost` 等主机名会被拒绝。访问公网需主动勾选「允许公网（低频）」或传入 `--allow-public-net`。
- 显式代理失败会显示实际路径及错误，不自动转为直连。TLS 证书与主机名校验持续启用。工具不做端口扫描、抓包或流量劫持。

## 如何读懂结果

1. **直连与系统路由**　`direct` 表示本次请求禁用 WinHTTP 代理继承。系统路由或全局 TUN 仍可能接管流量。
2. **ICMP 和可达性**　ICMP 不经过代理。ICMP 超时而 TCP 可达时显示 `icmp_timeout_tcp_reachable`。ICMPv6 尚未完整验证。
3. **代理与 DNS**　显式代理路径在本机解析代理端点，目标主机名交给代理。HTTP 代理对 HTTPS 使用 CONNECT 隧道，SOCKS5 使用 RFC 1928 CONNECT，两种路径均校验隧道内的 TLS 证书。
4. **延迟与状态码**　`http_ttfb_ms` 从请求开始计到完整响应头可读，含连接、代理握手和 TLS，不等待正文。HTTP 404 / 500 说明收到响应，仍需检查业务状态。显式 HTTP 代理返回 407 计为失败。
5. **统计范围**　总成功率汇总所有任务。延迟和 ICMP 指标按目标与实际路径分组，失败样本不计入延迟。有效延迟样本少于 3 个时，p50 / p95 显示「未知」，JSON 对应值为 `null`。

## 开发与验证

- [架构与数据流](docs/architecture.md) · [界面与动效](docs/design/gui-motion.md) · [后端优化设计](docs/design/backend-flow.md)
- [离线测试、性能对照与 Windows 桌面复测](docs/acceptance.md) · [开发计划](docs/development-plan.md) · [项目约束](AGENTS.md)

## 开源协议

NetScope 自有源码及文档采用 [MIT License](LICENSE)。复制、修改或重新分发时，请保留原版权与 MIT 许可声明。

构建好的 NetScope 程序可通过 CMake 安装到本地独立目录，许可证会随程序一起安装：

```powershell
cmake --install build\release --config Release --prefix out\NetScope
```

Qt 6 GUI 需要另行安装兼容的 Qt 运行库；本命令仅安装 NetScope 自有可执行文件和 LICENSE，不打包 Qt DLL 或 Visual C++ 运行库。使用已安装 Qt 时可将其 `bin` 目录加入 `PATH`。若另行分发 Qt 或其他第三方组件，应遵守各自许可证；MIT 不覆盖这些组件。参见 [Qt 授权说明](https://doc.qt.io/qt-6/licensing.html) 和 [Qt 开源许可义务](https://www.qt.io/development/open-source-lgpl-obligations)。
