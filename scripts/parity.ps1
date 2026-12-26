# Dulcelina 3d engine (c) copyright 2026 Colombian Developers
# Licensed under the GNU General Public License, version 2 (GPL-2.0).
# See LICENSE for details.
# ---------------------------------------------------------------------------
# parity.ps1 - Paridad entre backends (software = referencia, OpenGL)
#
#   powershell -File scripts/parity.ps1            # compara y falla si difiere
#   powershell -File scripts/parity.ps1 -Report    # solo informa, no falla
#
# Cada escena se captura con build/motor3d.exe en --renderer sw y gl, con
# --fixedstep para que ambos simulen exactamente los mismos frames. La
# captura GL (ventana x3) se reduce a 320x200 y se compara con
# tools/parity_check.py. Las imagenes y diffs quedan en build/parity/.
# Requiere una ventana real y OpenGL (no funciona en una sesion sin GPU).
# ---------------------------------------------------------------------------
param(
    [switch]$Report,
    [switch]$NoCapture,     # reutiliza las capturas de build/parity
    [int]$Frames = 60
)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
Push-Location $root
try {
    $exe = Join-Path $root "build\motor3d.exe"
    if (-not (Test-Path $exe)) {
        throw "Falta build\motor3d.exe; ejecuta: mingw32-make"
    }
    $py = (Get-Command python -ErrorAction SilentlyContinue)
    if (-not $py) { throw "No encuentro python en PATH" }
    $out = Join-Path $root "build\parity"
    if (-not (Test-Path $out)) { New-Item -ItemType Directory $out | Out-Null }

    # Escenas y umbrales, medidos tras quitar el HUD (filas 0..55 y las 10
    # ultimas, que cambian entre backends) y reducir 4x4 para anular el
    # tramado de 8 bpp: mean = diferencia media por canal (0..255),
    # bad = % de bloques con algun canal > 48 de diferencia.
    # known = discrepancia conocida y documentada: se informa como KNOWN y no
    # rompe el CI; quitar la marca al corregirla.
    # Umbrales = medida de referencia (12/2026, agua diferida en SW y shader
    # de agua de GL alineado con SW) + ~2 puntos de margen:
    #   isla 2.5/0.0%  planeta 4.7/0.0%  modelos 6.6/0.15%
    #   mundo_vivo 5.2/0.4%  streaming 3.6/0.3%
    $cases = @(
        @{ tag = "isla";       args = "--scene 0";          mean = 4.5; bad = 2.0; known = "" },
        @{ tag = "planeta";    args = "--scene 2";          mean = 6.5; bad = 2.0; known = "" },
        @{ tag = "modelos";    args = "--scene 3";          mean = 8.5; bad = 2.0; known = "" },
        @{ tag = "mundo_vivo"; args = "--scene 4";          mean = 7.5; bad = 2.5; known = "" },
        @{ tag = "streaming";  args = "--scene 5 --player"; mean = 5.5; bad = 2.5; known = "" },
        @{ tag = "islas6";     args = "--scene 6";          mean = 6.5; bad = 2.0; known = "" }
    )
    $mask = @("--mask-top", "56", "--mask-bottom", "10", "--blur", "4")

    $fails = 0
    $knownFails = 0
    foreach ($c in $cases) {
        $sw = Join-Path $out "$($c.tag)_sw.ppm"
        $gl = Join-Path $out "$($c.tag)_gl.ppm"
        $df = Join-Path $out "$($c.tag)_diff.ppm"
        $caps = @(@{ n = "sw"; p = $sw }, @{ n = "gl"; p = $gl })
        if ($NoCapture) { $caps = @() }
        else { Remove-Item -ErrorAction SilentlyContinue $sw, $gl, $df }
        foreach ($r in $caps) {
            # main_win32 no admite comillas en --shot: ruta relativa sin espacios.
            $rel = "build\parity\$($c.tag)_$($r.n).ppm"
            $a = "$($c.args) --renderer $($r.n) --fixedstep --mute --vsync 0 " +
                 "--frames $Frames --shot $rel"
            $proc = Start-Process -FilePath $exe -ArgumentList $a -PassThru -Wait `
                -WorkingDirectory $root
            if (-not (Test-Path $r.p)) {
                throw "sin captura $($r.n) para $($c.tag) (exit $($proc.ExitCode))"
            }
        }
        & python tools/parity_check.py $sw $gl --diff $df --tag $c.tag `
            --max-mean $c.mean --max-bad $c.bad @mask
        $code = $LASTEXITCODE
        if ($code -eq 1 -and $c.known) {
            Write-Output "  KNOWN ($($c.tag)): $($c.known)"
            $knownFails++
        } elseif ($code -ne 0) {
            $fails++
        } elseif ($c.known) {
            Write-Output "  $($c.tag) ya cumple: quitar la marca 'known'"
        }
    }
    if ($fails -gt 0) {
        Write-Output "paridad: $fails escena(s) fuera de tolerancia (ver build/parity)"
        if (-not $Report) { exit 1 }
    } else {
        Write-Output "paridad SW/GL: OK ($knownFails discrepancia(s) conocida(s))"
    }
}
finally {
    Pop-Location
}
