# Dulcelina 3d engine (c) copyright 2026 Colombian Developers
# Licensed under the GNU General Public License, version 2 (GPL-2.0).
# See LICENSE for details.
# ---------------------------------------------------------------------------
# ci.ps1 - Verificacion local (F2 del plan de mejoras)
#
#   powershell -File scripts/ci.ps1
#   powershell -File scripts/ci.ps1 -SkipDos -NoBench
#
# Hace: build headless con warnings, bateria de tests, regresion de hashes
# del bench y build de MS-DOS. El toolchain se toma de MINGW / MINGW32_MAKE
# o del valor por defecto del Makefile.
# ---------------------------------------------------------------------------
param(
    [switch]$SkipDos,
    [switch]$NoBench
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
Push-Location $root
try {
    $make = $env:MINGW32_MAKE
    if (-not $make) { $make = "mingw32-make" }

    if (-not (Get-Command $make -ErrorAction SilentlyContinue)) {
        $mingw = $env:MINGW
        if (-not $mingw) {
            $mingw = "D:/proyectos/macondo/macondo/.toolchain/mingw/mingw64"
        }
        $make = Join-Path $mingw "bin\mingw32-make.exe"
        if (-not (Test-Path $make)) {
            throw "No encuentro mingw32-make. Define MINGW o MINGW32_MAKE."
        }
    }

    Write-Output "== build headless =="
    & $make -B headless
    if ($LASTEXITCODE) { throw "build headless fallo" }

    Write-Output "== tests =="
    & $make test
    if ($LASTEXITCODE) { throw "tests fallo" }

    if (-not $NoBench) {
        Write-Output "== bench / regresion visual =="
        & powershell -NoProfile -ExecutionPolicy Bypass `
            -File (Join-Path $PSScriptRoot "bench.ps1") -Check
        if ($LASTEXITCODE) { throw "regresion del bench" }
    }

    if (-not $SkipDos) {
        Write-Output "== build MS-DOS =="
        & $make -B -f Makefile.dos
        if ($LASTEXITCODE) { throw "build DOS fallo" }
    }

    Write-Output "CI OK"
}
finally {
    Pop-Location
}
