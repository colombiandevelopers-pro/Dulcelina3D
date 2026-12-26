# Dulcelina 3d engine (c) copyright 2026 Colombian Developers
# Licensed under the GNU General Public License, version 2 (GPL-2.0).
# See LICENSE for details.
# ---------------------------------------------------------------------------
# bench.ps1 - Linea base de rendimiento (F0 del plan de mejoras)
#
#   powershell -File scripts/bench.ps1                 # imprime el CSV
#   powershell -File scripts/bench.ps1 -Out build\bench.csv
#   powershell -File scripts/bench.ps1 -Check          # compara hashes
#   powershell -File scripts/bench.ps1 -UpdateGolden   # fija la referencia
#
# Cada escena se simula y renderiza N frames en headless. El hash FNV-1a del
# framebuffer detecta cambios visuales; los contadores de spans/pixeles
# indican donde se consume el rasterizador.
# ---------------------------------------------------------------------------
param(
    [int]$Frames = 60,
    [string]$Out = "",
    [switch]$Check,
    [switch]$UpdateGolden
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
Push-Location $root
try {
    $exe = Join-Path $root "build\mw3d_headless.exe"
    if (-not (Test-Path $exe)) {
        throw "Falta build\mw3d_headless.exe; ejecuta: mingw32-make headless"
    }

    $lines = New-Object System.Collections.Generic.List[string]
    $lines.Add("frames=$Frames")

    foreach ($s in 0..5) {
        $raw = & $exe --scene $s --frames $Frames --bench --out "build\bench_scene$s.ppm"
        $bench = $raw | Where-Object { $_ -like "bench,*" } | Select-Object -First 1
        if (-not $bench) { $bench = "bench,scene=$s,FAILED" }
        $lines.Add($bench)
        Write-Output $bench
    }
    # Escena 6 (planeta cubo-esfera): informativa, no forma parte del golden.
    $raw6 = & $exe --scene 6 --frames $Frames --bench --out "build\bench_scene6.ppm"
    $bench6 = $raw6 | Where-Object { $_ -like "bench,*" } | Select-Object -First 1
    if ($bench6) { $lines.Add($bench6); Write-Output $bench6 }

    if ($Out) {
        $lines | Set-Content -Path $Out -Encoding ascii
        Write-Output "escrito $Out"
    }

    $golden = Join-Path $root "tests\bench_golden.txt"
    if ($UpdateGolden) {
        $lines | Set-Content -Path $golden -Encoding ascii
        Write-Output "golden actualizado: $golden"
    } elseif ($Check) {
        if (-not (Test-Path $golden)) {
            throw "No existe $golden; genera uno con -UpdateGolden"
        }
        $fails = 0
        foreach ($w in (Get-Content $golden)) {
            if ($w -notmatch '^bench,') { continue }
            $tag = ($w -split ',')[1]
            $m = $lines | Where-Object { $_ -match '^bench,' -and ($_ -split ',')[1] -eq $tag } |
                 Select-Object -First 1
            $wh = if ($w -match 'hash=([0-9a-fA-F]+)') { $Matches[1] } else { '' }
            $mh = if ($m -and $m -match 'hash=([0-9a-fA-F]+)') { $Matches[1] } else { '' }
            if ($wh -ne $mh) {
                Write-Output "REGRESION: $tag golden=$wh actual=$mh"
                $fails++
            }
        }
        if ($fails -gt 0) { exit 1 }
        Write-Output "regresion visual: OK"
    }
}
finally {
    Pop-Location
}
