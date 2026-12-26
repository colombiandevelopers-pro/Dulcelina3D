# Dulcelina 3d engine (c) copyright 2026 Colombian Developers
# Licensed under the GNU General Public License, version 2 (GPL-2.0).
# See LICENSE for details.
# Captura el framebuffer real del core DOSBox Pure via comando de red de
# RetroArch, manteniendo la ventana en primer plano para que el emulador no
# se ralentice.
#
# Uso:
#   powershell -File scripts/screenshot_dos.ps1 -Conf <ruta.conf> -Out <salida.png> [-Wait 45]
param(
    [Parameter(Mandatory=$true)][string]$Conf,
    [Parameter(Mandatory=$true)][string]$Out,
    [int]$Wait = 45
)

$ErrorActionPreference = "Stop"
$core = "C:\RetroArch-Win64\cores\dosbox_pure_libretro.dll"
$ra = "C:\RetroArch-Win64\retroarch.exe"
$contentDir = Split-Path -Parent $Conf
$shotsDir = Join-Path $contentDir "shots"
$append = Join-Path $contentDir "ra_network.cfg"

New-Item -ItemType Directory -Force -Path $shotsDir | Out-Null
New-Item -ItemType Directory -Force -Path (Split-Path -Parent $Out) | Out-Null

@"
network_cmd_enable = "true"
network_cmd_port = "55355"
pause_nonactive = "false"
screenshot_directory = "$($shotsDir.Replace('\','\\'))"
"@ | Set-Content $append

Get-ChildItem $shotsDir -Filter *.png -ErrorAction SilentlyContinue | Remove-Item -Force
Get-Process -Name retroarch -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 500

$p = Start-Process -FilePath $ra `
    -ArgumentList @('-L', $core, $Conf, '--appendconfig', $append) `
    -WorkingDirectory $contentDir -PassThru

# Mantener la ventana al frente: si queda en segundo plano, DOSBox Pure puede
# quedar throttled y el arranque tarda decenas de segundos.
Start-Sleep -Seconds 2
$p.Refresh()
if ($p.MainWindowHandle -ne [IntPtr]::Zero) {
    Add-Type @"
using System;
using System.Runtime.InteropServices;
public class RaWin {
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int cx, int cy, uint f);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int c);
}
"@
    [void][RaWin]::ShowWindow($p.MainWindowHandle, 9)
    [void][RaWin]::SetWindowPos($p.MainWindowHandle, [IntPtr]::new(-1), 0, 0, 0, 0, 0x0003)
    [void][RaWin]::SetForegroundWindow($p.MainWindowHandle)
}

Start-Sleep -Seconds $Wait

$udp = New-Object System.Net.Sockets.UdpClient
$bytes = [System.Text.Encoding]::ASCII.GetBytes("SCREENSHOT")
[void]$udp.Send($bytes, $bytes.Length, "127.0.0.1", 55355)
Start-Sleep -Seconds 3

$shot = Get-ChildItem $shotsDir -Filter *.png | Sort-Object LastWriteTime | Select-Object -Last 1
if (-not $shot) {
    Write-Output "ERROR: RetroArch no genero captura"
    if (-not $p.HasExited) { $p.Kill() }
    exit 1
}
Copy-Item -Force $shot.FullName $Out
Write-Output "captura: $Out ($((Get-Item $Out).Length) bytes)"

if (-not $p.HasExited) { $p.Kill() }
