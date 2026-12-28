param(
    [Parameter(Mandatory = $true)][int]$Hwnd,
    [Parameter(Mandatory = $true)][string]$OutPath
)

$ErrorActionPreference = 'Stop'

Add-Type -AssemblyName System.Drawing
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class NetScopeCapture {
    [StructLayout(LayoutKind.Sequential)]
    public struct RECT { public int Left, Top, Right, Bottom; }
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hWnd, out RECT rect);
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr hWnd, IntPtr hdcBlt, uint nFlags);
    [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr value);
}
'@

# PER_MONITOR_AWARE_V2 so virtualized coordinates match the Qt window's physical pixels.
[NetScopeCapture]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null

$rect = New-Object NetScopeCapture+RECT
if (-not [NetScopeCapture]::GetWindowRect([IntPtr]$Hwnd, [ref]$rect)) {
    throw "GetWindowRect failed for hwnd $Hwnd"
}
$width = $rect.Right - $rect.Left
$height = $rect.Bottom - $rect.Top
if ($width -le 0 -or $height -le 0) { throw "Invalid window size ${width}x${height}" }

$bmp = New-Object System.Drawing.Bitmap($width, $height)
$gfx = [System.Drawing.Graphics]::FromImage($bmp)
try {
    $hdc = $gfx.GetHdc()
    try {
        if (-not [NetScopeCapture]::PrintWindow([IntPtr]$Hwnd, $hdc, 2)) {
            throw "PrintWindow failed for hwnd $Hwnd"
        }
    } finally {
        $gfx.ReleaseHdc($hdc)
    }
    $dir = Split-Path -Parent $OutPath
    if (-not (Test-Path -LiteralPath $dir)) { New-Item -ItemType Directory -Path $dir | Out-Null }
    $bmp.Save($OutPath, [System.Drawing.Imaging.ImageFormat]::Png)
    Write-Output "CAPTURED $OutPath ${width}x${height}"
} finally {
    $gfx.Dispose()
    $bmp.Dispose()
}
