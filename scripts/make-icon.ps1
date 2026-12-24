# Generates resources\lightcleaner.ico from code (rounded accent tile with a
# white sparkle sweep). Run once; the ico is committed as a binary resource.
param(
    [string]$OutPath = (Join-Path $PSScriptRoot '..\resources\lightcleaner.ico')
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

function New-IconBitmap([int]$size) {
    $bmp = New-Object System.Drawing.Bitmap($size, $size, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::AntiAlias
    $g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
    $g.Clear([System.Drawing.Color]::Transparent)

    $pad = [float]($size * 0.06)
    $rect = New-Object System.Drawing.RectangleF($pad, $pad, [float]($size - 2 * $pad), [float]($size - 2 * $pad))
    $radius = [float]($size * 0.22)
    $path = New-Object System.Drawing.Drawing2D.GraphicsPath
    $d = $radius * 2
    $path.AddArc($rect.X, $rect.Y, $d, $d, 180, 90)
    $path.AddArc($rect.Right - $d, $rect.Y, $d, $d, 270, 90)
    $path.AddArc($rect.Right - $d, $rect.Bottom - $d, $d, $d, 0, 90)
    $path.AddArc($rect.X, $rect.Bottom - $d, $d, $d, 90, 90)
    $path.CloseFigure()

    $c1 = [System.Drawing.Color]::FromArgb(255, 18, 108, 214)
    $c2 = [System.Drawing.Color]::FromArgb(255, 0, 168, 170)
    $brush = New-Object System.Drawing.Drawing2D.LinearGradientBrush($rect, $c1, $c2, [float]45)
    $g.FillPath($brush, $path)

    # White four-point sparkle: big one centered-left, small one upper-right.
    function Add-Sparkle($cx, $cy, $r, $color) {
        $p = New-Object System.Drawing.Drawing2D.GraphicsPath
        $k = [float]($r * 0.28)
        $p.AddBezier([float]($cx), [float]($cy - $r), [float]($cx + $k), [float]($cy - $k), [float]($cx + $k), [float]($cy - $k), [float]($cx + $r), [float]$cy)
        $p.AddBezier([float]($cx + $r), [float]$cy, [float]($cx + $k), [float]($cy + $k), [float]($cx + $k), [float]($cy + $k), [float]$cx, [float]($cy + $r))
        $p.AddBezier([float]$cx, [float]($cy + $r), [float]($cx - $k), [float]($cy + $k), [float]($cx - $k), [float]($cy + $k), [float]($cx - $r), [float]$cy)
        $p.AddBezier([float]($cx - $r), [float]$cy, [float]($cx - $k), [float]($cy - $k), [float]($cx - $k), [float]($cy - $k), [float]$cx, [float]($cy - $r))
        $p.CloseFigure()
        $b = New-Object System.Drawing.SolidBrush($color)
        $g.FillPath($b, $p)
        $b.Dispose(); $p.Dispose()
    }
    Add-Sparkle ([float]($size * 0.43)) ([float]($size * 0.52)) ([float]($size * 0.28)) ([System.Drawing.Color]::White)
    Add-Sparkle ([float]($size * 0.70)) ([float]($size * 0.32)) ([float]($size * 0.14)) ([System.Drawing.Color]::FromArgb(235, 255, 255, 255))
    Add-Sparkle ([float]($size * 0.68)) ([float]($size * 0.72)) ([float]($size * 0.075)) ([System.Drawing.Color]::FromArgb(200, 255, 255, 255))

    $brush.Dispose(); $path.Dispose(); $g.Dispose()
    return $bmp
}

$sizes = @(16, 20, 24, 32, 40, 48, 64, 128, 256)
$pngs = @()
foreach ($s in $sizes) {
    $bmp = New-IconBitmap $s
    $ms = New-Object System.IO.MemoryStream
    $bmp.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png)
    $pngs += ,$ms.ToArray()
    $bmp.Dispose(); $ms.Dispose()
}

$outDir = Split-Path -Parent $OutPath
if (-not (Test-Path $outDir)) { New-Item -ItemType Directory -Force -Path $outDir | Out-Null }
$fs = [System.IO.File]::Create($OutPath)
$bw = New-Object System.IO.BinaryWriter($fs)
$bw.Write([uint16]0); $bw.Write([uint16]1); $bw.Write([uint16]$sizes.Count)
$offset = 6 + 16 * $sizes.Count
for ($i = 0; $i -lt $sizes.Count; $i++) {
    $s = $sizes[$i]
    $bw.Write([byte]$(if ($s -ge 256) { 0 } else { $s }))
    $bw.Write([byte]$(if ($s -ge 256) { 0 } else { $s }))
    $bw.Write([byte]0); $bw.Write([byte]0)
    $bw.Write([uint16]1); $bw.Write([uint16]32)
    $bw.Write([uint32]$pngs[$i].Length)
    $bw.Write([uint32]$offset)
    $offset += $pngs[$i].Length
}
foreach ($png in $pngs) { $bw.Write($png) }
$bw.Dispose(); $fs.Dispose()
Write-Host "wrote $OutPath ($((Get-Item $OutPath).Length) bytes)"
