# NetScope GUI 启动脚本：仅在当前进程 PATH 注入本地 Qt6，不修改系统设置
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$qtBin = Join-Path $root '.qt\6.8.3\msvc2022_64\bin'
$exe = Join-Path $root 'build\release\src\gui\Release\netscope_gui.exe'
if (-not (Test-Path -LiteralPath $exe)) {
    throw "未找到 GUI 可执行文件：$exe，请先运行 cmake 构建"
}
if (Test-Path -LiteralPath $qtBin) {
    $env:PATH = $qtBin + ';' + $env:PATH
}
& $exe
