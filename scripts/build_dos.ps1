# Dulcelina 3d engine (c) copyright 2026 Colombian Developers
# Licensed under the GNU General Public License, version 2 (GPL-2.0).
# See LICENSE for details.
# Build de MS-DOS (DJGPP 32 bits) usando el toolchain compartido.
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

$mingw = "D:\proyectos\macondo\macondo\.toolchain\mingw\mingw64"
$env:PATH = "$mingw\bin;" + $env:PATH
& "$mingw\bin\mingw32-make.exe" -f Makefile.dos
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
Write-Host "OK: build/dos/MW3D.EXE, build/dos/MW3DSHOT.EXE y build/dos/DEMO.MDL"
