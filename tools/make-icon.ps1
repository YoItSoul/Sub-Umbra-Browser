Add-Type -AssemblyName System.Drawing
$root = Split-Path -Parent $PSScriptRoot
$out = Join-Path $root 'assets\umbra.ico'

function New-Mark([int]$size) {
    $k = 8; $S = $size * $k
    $pad = [Math]::Max(0.5, $size * 0.03) * $k

    $style = if ($size -le 24) { [System.Drawing.FontStyle]::Bold } else { [System.Drawing.FontStyle]::Regular }
    $face = if ($size -le 24) { 'Segoe UI' } elseif ($size -le 40) { 'Segoe UI Semibold' } else { 'Segoe UI Semilight' }
    $u = New-Object System.Drawing.Drawing2D.GraphicsPath
    $u.AddString('u', (New-Object System.Drawing.FontFamily $face), [int]$style, $S * 0.72, (New-Object System.Drawing.PointF 0, 0), [System.Drawing.StringFormat]::GenericTypographic)
    $b = $u.GetBounds()
    $h = if ($size -le 24) { $S * 0.46 } else { $S * 0.40 }
    $scale = $h / $b.Height
    $m = New-Object System.Drawing.Drawing2D.Matrix
    $m.Translate($S / 2, $S / 2); $m.Scale($scale, $scale); $m.Translate(-($b.X + $b.Width / 2), -($b.Y + $b.Height / 2))
    $u.Transform($m)

    $big = New-Object System.Drawing.Bitmap $S, $S, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($big)
    $g.SmoothingMode = 'AntiAlias'; $g.PixelOffsetMode = 'HighQuality'
    $g.Clear([System.Drawing.Color]::Transparent)
    $grad = New-Object System.Drawing.Drawing2D.LinearGradientBrush (New-Object System.Drawing.PointF 0, $pad), (New-Object System.Drawing.PointF 0, ($S - $pad)), ([System.Drawing.Color]::FromArgb(255, 112, 112, 120)), ([System.Drawing.Color]::FromArgb(255, 0, 0, 0))
    $g.FillEllipse($grad, $pad, $pad, $S - 2 * $pad, $S - 2 * $pad)
    $g.FillPath((New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::White)), $u)
    $g.Dispose()

    $bmp = New-Object System.Drawing.Bitmap $size, $size, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.InterpolationMode = 'HighQualityBicubic'; $g.PixelOffsetMode = 'HighQuality'; $g.CompositingQuality = 'HighQuality'
    $g.Clear([System.Drawing.Color]::Transparent)
    $g.DrawImage($big, 0, 0, $size, $size)
    $g.Dispose(); $big.Dispose()
    return $bmp
}

$sizes = 256, 64, 48, 40, 32, 24, 20, 16
$pngs = foreach ($sz in $sizes) {
    $b = New-Mark $sz
    $ms = New-Object System.IO.MemoryStream; $b.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png); $b.Dispose()
    , $ms.ToArray()
}
$fs = [System.IO.File]::Create($out); $bw = New-Object System.IO.BinaryWriter $fs
$bw.Write([UInt16]0); $bw.Write([UInt16]1); $bw.Write([UInt16]$sizes.Count)
$offset = 6 + 16 * $sizes.Count
for ($i = 0; $i -lt $sizes.Count; $i++) {
    $sz = $sizes[$i]; $d = if ($sz -ge 256) { 0 } else { $sz }
    $bw.Write([byte]$d); $bw.Write([byte]$d); $bw.Write([byte]0); $bw.Write([byte]0)
    $bw.Write([UInt16]1); $bw.Write([UInt16]32); $bw.Write([UInt32]$pngs[$i].Length); $bw.Write([UInt32]$offset)
    $offset += $pngs[$i].Length
}
foreach ($p in $pngs) { $bw.Write($p) }
$bw.Close()

$prev = New-Object System.Drawing.Bitmap 720, 600
$g = [System.Drawing.Graphics]::FromImage($prev)
$g.FillRectangle((New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(255, 24, 24, 30))), 0, 0, 720, 300)
$x = 10
$g.FillRectangle((New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(255, 238, 238, 242))), 0, 300, 720, 300)
foreach ($sz in 256, 64, 48, 32, 24, 16) { $m = New-Mark $sz; $g.DrawImageUnscaled($m, $x, 20); $g.DrawImageUnscaled($m, $x, 320); $x += $sz + 20 }
$g.Dispose()
$prev.Save((Join-Path $root 'assets\umbra-preview.png'), [System.Drawing.Imaging.ImageFormat]::Png)
(New-Mark 512).Save((Join-Path $root 'assets\umbra-512.png'), [System.Drawing.Imaging.ImageFormat]::Png)
Write-Output "Wrote $out"
