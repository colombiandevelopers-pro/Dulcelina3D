# Dulcelina 3d engine (c) copyright 2026 Colombian Developers
# Licensed under the GNU General Public License, version 2 (GPL-2.0).
# See LICENSE for details.
param(
    [Parameter(Mandatory = $true)][string]$Source,
    [Parameter(Mandatory = $true)][string]$Output,
    [int]$Width = 128,
    [int]$Height = 128
)
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Drawing
$src = [System.Drawing.Image]::FromFile($Source)
try {
    $bmp = New-Object System.Drawing.Bitmap($Width, $Height,
                                             [System.Drawing.Imaging.PixelFormat]::Format24bppRgb)
    try {
        $g = [System.Drawing.Graphics]::FromImage($bmp)
        try {
            $g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
            $g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
            $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::HighQuality
            $g.DrawImage($src, 0, 0, $Width, $Height)
        } finally {
            $g.Dispose()
        }
        $bmp.Save($Output, [System.Drawing.Imaging.ImageFormat]::Bmp)
    } finally {
        $bmp.Dispose()
    }
} finally {
    $src.Dispose()
}
