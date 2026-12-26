# Dulcelina 3d engine (c) copyright 2026 Colombian Developers
# Licensed under the GNU General Public License, version 2 (GPL-2.0).
# See LICENSE for details.
# Genera las capturas de documentacion:
#   build/shots/*.ppm  -> docs/img/*.png (Windows / headless)
#   docs/img/06_dos_*.png (via RetroArch + DOSBox Pure, opcional)
param(
    [switch]$Dos
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

$mingw = "D:\proyectos\macondo\macondo\.toolchain\mingw\mingw64"
$ffmpeg = "D:\proyectos\macondo\macondo\.toolchain\common\ffmpeg\windows-x64\ffmpeg.exe"

$env:PATH = "$mingw\bin;" + $env:PATH
& "$mingw\bin\mingw32-make.exe" shots | Out-Null
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

New-Item -ItemType Directory -Force -Path docs/img | Out-Null
$names = @{
    "01_isla" = "01_isla"
    "02_isla_suelo" = "02_isla_suelo"
    "03_portal_a" = "03_portal_a"
    "04_portal_b" = "04_portal_b"
    "05_portal_c" = "05_portal_c"
    "06_planeta" = "08_planeta"
    "07_sistema_b" = "12_sistema_b"
    "07_planeta_vuelta" = "09_planeta_camino"
    "08_planeta_retorno" = "10_planeta_retorno"
    "09_vuelo" = "13_vuelo"
    "15_modelo" = "15_modelo"
    "16_galeria_gl" = "16_galeria_gl"
    "17_mundo_vivo" = "17_mundo_vivo_gl"
    "18_mundo_vivo_sw" = "18_mundo_vivo_sw"
}
foreach ($k in $names.Keys) {
    $ppm = "build/shots/$k.ppm"
    $png = "docs/img/$($names[$k]).png"
    if (Test-Path $ppm) {
        & $ffmpeg -y -loglevel error -i $ppm $png
        Write-Output "PNG: $png"
    }
}

if ($Dos) {
    $env:PATH = "$mingw\bin;" + $env:PATH
    & "$mingw\bin\mingw32-make.exe" -f Makefile.dos | Out-Null

    $base = Get-Content "dist/dos/MW3D.conf" -Raw
    ($base -replace 'MW3D\.EXE', 'MW3D.EXE -free') | Set-Content "build/dos/FOTO_ISLA.conf" -NoNewline
    ($base -replace 'MW3D\.EXE', 'MW3D.EXE -scene 1') | Set-Content "build/dos/FOTO_PORTAL.conf" -NoNewline
    ($base -replace 'MW3D\.EXE', 'MW3D.EXE -scene 2') | Set-Content "build/dos/FOTO_PLANETA.conf" -NoNewline

    & powershell -ExecutionPolicy Bypass -File scripts/screenshot_dos.ps1 `
        -Conf "$root/build/dos/FOTO_ISLA.conf" -Out "$root/docs/img/06_dos_isla.png" -Wait 45
    & powershell -ExecutionPolicy Bypass -File scripts/screenshot_dos.ps1 `
        -Conf "$root/build/dos/FOTO_PORTAL.conf" -Out "$root/docs/img/07_dos_portal.png" -Wait 45
    & powershell -ExecutionPolicy Bypass -File scripts/screenshot_dos.ps1 `
        -Conf "$root/build/dos/FOTO_PLANETA.conf" -Out "$root/docs/img/11_dos_planeta.png" -Wait 60

    & powershell -ExecutionPolicy Bypass -File scripts/screenshot_dos.ps1 `
        -Conf "$root/build/dos/FLIGHT.conf" -Out "$root/build/dos_flight_screen.png" -Wait 30
    if (Test-Path "$root/build/dos/FLIGHT.PPM") {
        & $ffmpeg -y -loglevel error -i "$root/build/dos/FLIGHT.PPM" "$root/docs/img/14_dos_vuelo.png"
        Write-Output "PNG: docs/img/14_dos_vuelo.png"
    }
}
