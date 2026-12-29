<#
Makes windows/Summit.ico from resources/artwork/launcher.png, the icon of the
Android and Linux builds. Run it after the artwork changes; the output is
checked in. It needs nothing but Windows:

    powershell -ExecutionPolicy Bypass -File tools\windows\make-icon.ps1
#>
param([string]$Output)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$root = Split-Path (Split-Path $PSScriptRoot)
if (-not $Output) { $Output = Join-Path $root 'windows\Summit.ico' }

# Small icons at 100 % to 300 %, large ones, and Explorer's largest view.
$sizes = 16, 20, 24, 28, 32, 40, 48, 64, 96, 128, 256
$art = [Drawing.Bitmap]::new((Join-Path $root 'resources\artwork\launcher.png'))
$images = @()
foreach ($size in $sizes) {
    $bitmap = [Drawing.Bitmap]::new($size, $size, [Drawing.Imaging.PixelFormat]::Format32bppPArgb)
    $graphics = [Drawing.Graphics]::FromImage($bitmap)
    $graphics.CompositingMode = 'SourceCopy'
    $graphics.InterpolationMode = 'HighQualityBicubic'
    $graphics.PixelOffsetMode = 'HighQuality'
    # Without it the edges blend with the outside of the picture.
    $edges = [Drawing.Imaging.ImageAttributes]::new()
    $edges.SetWrapMode('TileFlipXY')
    $graphics.DrawImage($art, [Drawing.Rectangle]::new(0, 0, $size, $size), 0, 0, $art.Width, $art.Height, 'Pixel', $edges)
    $graphics.Dispose()
    $plain = $bitmap.Clone([Drawing.Rectangle]::new(0, 0, $size, $size), [Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $stream = [IO.MemoryStream]::new()
    $plain.Save($stream, [Drawing.Imaging.ImageFormat]::Png)
    $images += , $stream.ToArray()
    $plain.Dispose()
    $bitmap.Dispose()
}
$art.Dispose()

$file = [IO.MemoryStream]::new()
$writer = [IO.BinaryWriter]::new($file)
$writer.Write([uint16]0); $writer.Write([uint16]1); $writer.Write([uint16]$sizes.Count)
$offset = 6 + 16 * $sizes.Count
for ($i = 0; $i -lt $sizes.Count; $i++) {
    $side = [byte]($sizes[$i] % 256) # 256 is written as 0
    $writer.Write($side); $writer.Write($side); $writer.Write([byte]0); $writer.Write([byte]0)
    $writer.Write([uint16]1); $writer.Write([uint16]32)
    $writer.Write([uint32]$images[$i].Length); $writer.Write([uint32]$offset)
    $offset += $images[$i].Length
}
foreach ($image in $images) { $writer.Write($image) }
$writer.Flush()
[IO.File]::WriteAllBytes($Output, $file.ToArray())
"Wrote $Output ($($sizes -join ', ') pixels, $($file.Length) bytes)"
