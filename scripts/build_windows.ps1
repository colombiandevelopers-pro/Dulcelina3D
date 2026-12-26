# Dulcelina 3d engine (c) copyright 2026 Colombian Developers
# Licensed under the GNU General Public License, version 2 (GPL-2.0).
# See LICENSE for details.
# Build de escritorio (Windows x64) usando el toolchain compartido.
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

$mingw = "D:\proyectos\macondo\macondo\.toolchain\mingw\mingw64"
$env:PATH = "$mingw\bin;" + $env:PATH
& "$mingw\bin\mingw32-make.exe" all headless
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
Write-Host "OK: build/motor3d.exe, build/motor3d_planeta.exe, build/motor3d_archi.exe, build/motor3d_modelos.exe, build/mw3d_headless.exe y build/DEMO.MDL"
