# Run from the repository root with the two Release executables already built.
param(
    [string]$Baseline = 'build\bench-base\Release\netscope_bench.exe',
    [string]$Candidate = 'build\bench-current\Release\netscope_bench.exe',
    [string]$QtBin = '.qt\6.8.3\msvc2022_64\bin',
    [ValidateRange(1, 50)][int]$Pairs = 8
)
$ErrorActionPreference = 'Stop'
$executables = @{
    base = (Resolve-Path -LiteralPath $Baseline).Path
    current = (Resolve-Path -LiteralPath $Candidate).Path
}
$qt = (Resolve-Path -LiteralPath $QtBin).Path
$root = Join-Path (Get-Location).Path ('artifacts\backend-flow\pairs-' + (Get-Date -Format 'yyyyMMdd-HHmmss-fff'))
New-Item -ItemType Directory -Path $root | Out-Null
$names = 'load_ms','stats_ms','chart_ms','export_ms','append_ms','construct_ms','click_ms','ready_ms'
$oldPath = $env:PATH
$oldScale = $env:QT_SCALE_FACTOR
Push-Location -LiteralPath $root
try {
    $env:PATH = "$qt;$oldPath"
    $env:QT_SCALE_FACTOR = '1'
    & $executables.base --prepare *> 'prepare.log'
    if ($LASTEXITCODE -ne 0) { throw "Preparation failed in $root" }
    Get-FileHash -LiteralPath input\history.jsonl | Format-List | Out-File fixture.txt
    Write-Output $root
    $rows = @()
    for ($pair = 1; $pair -le $Pairs; ++$pair) {
        $order = if ($pair % 2) { 'base','current' } else { 'current','base' }
        foreach ($version in $order) {
            $log = "$pair-$version.log"
            & $executables[$version] *> $log
            $code = $LASTEXITCODE
            $line = Get-Content -LiteralPath $log | Where-Object { $_ -match '^BENCH [0-9]' }
            $record = [ordered]@{pair = $pair; version = $version; exit_code = $code}
            if ($code -ne 0 -or !$line) { throw "Verification failed ($code) in $root\$log" }
            $values = $line.Split(' ')
            if ($values.Count -ne ($names.Count + 1)) { throw "Invalid timing line in $log" }
            for ($n = 0; $n -lt $names.Count; ++$n) {
                $record[$names[$n]] = [double]::Parse($values[$n+1], [Globalization.CultureInfo]::InvariantCulture)
            }
            $rows += [PSCustomObject]$record
            $rows | Export-Csv -NoTypeInformation -Path 'timings.csv'
            Write-Output "$pair $version $line"
        }
    }
    $summaries = foreach ($version in 'base','current') {
        foreach ($name in $names) {
            $sorted = @($rows | Where-Object version -eq $version | ForEach-Object { $_.$name } | Sort-Object)
            $middle = ($sorted[[int][Math]::Floor(($Pairs-1)/2)] + $sorted[[int][Math]::Floor($Pairs/2)]) / 2
            "$version $name $Pairs/$Pairs median=$middle range=$($sorted[0])..$($sorted[-1])"
        }
    }
    $summaries | Tee-Object -FilePath 'summary.txt'
} finally {
    $env:PATH = $oldPath
    $env:QT_SCALE_FACTOR = $oldScale
    Pop-Location
}
