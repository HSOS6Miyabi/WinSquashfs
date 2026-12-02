# SPDX-License-Identifier: GPL-3.0-only
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$iconPath = Join-Path $root 'src/App/Assets/app-icon.ico'
function Read-IconArtwork([string]$path) {
    $data = [IO.File]::ReadAllBytes($path)
    if ($data.Length -lt 6 -or [BitConverter]::ToUInt16($data,0) -ne 0 -or [BitConverter]::ToUInt16($data,2) -ne 1) {
        throw "Invalid icon file: $path"
    }
    $count = [BitConverter]::ToUInt16($data,4)
    if ($count -eq 0 -or 6+16*$count -gt $data.Length) { throw "Invalid icon directory: $path" }
    $images = for ($i=0; $i -lt $count; $i++) {
        $entry = 6+16*$i
        $width = if ($data[$entry] -eq 0) { 256 } else { [int]$data[$entry] }
        $height = if ($data[$entry+1] -eq 0) { 256 } else { [int]$data[$entry+1] }
        $size = [BitConverter]::ToUInt32($data,$entry+8)
        $offset = [BitConverter]::ToUInt32($data,$entry+12)
        if ($size -lt 8 -or ([long]$offset+$size) -gt $data.Length) { continue }
        if ([BitConverter]::ToUInt64($data,[int]$offset) -eq [UInt64]0x0A1A0A0D474E5089) {
            [pscustomobject]@{Area=$width*$height; Offset=[int]$offset; Length=[int]$size}
        }
    }
    $png = $images | Sort-Object Area -Descending | Select-Object -First 1
    if ($png) {
        $stream = [IO.MemoryStream]::new($data,$png.Offset,$png.Length,$false)
        try {
            $image = [Drawing.Image]::FromStream($stream,$false,$true)
            try { return [Drawing.Bitmap]::new($image) } finally { $image.Dispose() }
        } finally { $stream.Dispose() }
    }
    $icon = [Drawing.Icon]::new($path,48,48)
    try {
        $bitmap = [Drawing.Bitmap]::new(256,256,[Drawing.Imaging.PixelFormat]::Format32bppArgb)
        $graphics = [Drawing.Graphics]::FromImage($bitmap)
        try {
            $graphics.Clear([Drawing.Color]::Transparent)
            $graphics.DrawIcon($icon,[Drawing.Rectangle]::new(0,0,256,256))
        } finally { $graphics.Dispose() }
        return $bitmap
    } finally { $icon.Dispose() }
}
$logo = Read-IconArtwork $iconPath
function New-Color([string]$hex) { [Drawing.ColorTranslator]::FromHtml($hex) }
function Draw-Artwork([string]$name, [int]$width, [int]$height, [scriptblock]$draw) {
    $bitmap = [Drawing.Bitmap]::new($width, $height, [Drawing.Imaging.PixelFormat]::Format24bppRgb)
    $g = [Drawing.Graphics]::FromImage($bitmap)
    try {
        $g.SmoothingMode = [Drawing.Drawing2D.SmoothingMode]::AntiAlias
        $g.InterpolationMode = [Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
        $g.TextRenderingHint = [Drawing.Text.TextRenderingHint]::AntiAliasGridFit
        & $draw $g $width $height
        $destination = Join-Path $PSScriptRoot $name
        $bitmap.Save($destination, [Drawing.Imaging.ImageFormat]::Bmp)
    } finally { $g.Dispose(); $bitmap.Dispose() }
}
try {
    Draw-Artwork 'wizard.bmp' 492 942 {
        param($g,$w,$h)
        $bounds = [Drawing.Rectangle]::new(0,0,$w,$h)
        $bg = [Drawing.Drawing2D.LinearGradientBrush]::new($bounds,(New-Color '#10263D'),(New-Color '#0A1829'),[single]90)
        $line = [Drawing.Pen]::new((New-Color '#274F70'),[single]2)
        $accent = [Drawing.SolidBrush]::new((New-Color '#59B8FA'))
        $white = [Drawing.SolidBrush]::new((New-Color '#F5FAFF'))
        $font = [Drawing.Font]::new('Segoe UI Semibold',[single]36,[Drawing.FontStyle]::Regular,[Drawing.GraphicsUnit]::Pixel)
        $center = [Drawing.StringFormat]::new()
        try {
            $g.FillRectangle($bg,$bounds)
            $g.FillRectangle($accent,40,66,58,5)
            $g.DrawEllipse($line,-240,550,760,760)
            $g.DrawEllipse($line,-205,585,690,690)
            $g.DrawEllipse($line,-170,620,620,620)
            $g.DrawImage($logo,[Drawing.Rectangle]::new(118,214,256,256))
            $center.Alignment = [Drawing.StringAlignment]::Center
            $center.LineAlignment = [Drawing.StringAlignment]::Center
            $textBounds = [Drawing.RectangleF]::new(22,489,448,76)
            if ($g.MeasureString('WinArchiveFSPro',$font).Width -gt $textBounds.Width) { throw 'Installer product name exceeds the artwork bounds' }
            $g.DrawString('WinArchiveFSPro',$font,$white,$textBounds,$center)
            $g.FillRectangle($accent,218,589,56,4)
        } finally { $center.Dispose();$font.Dispose();$white.Dispose();$accent.Dispose();$line.Dispose();$bg.Dispose() }
    }
    Draw-Artwork 'header.bmp' 450 171 {
        param($g,$w,$h)
        $g.Clear([Drawing.Color]::White)
        $rule = [Drawing.SolidBrush]::new((New-Color '#E3EDF5'))
        try {
            $g.FillRectangle($rule,0,166,$w,5)
            $g.DrawImage($logo,[Drawing.Rectangle]::new(270,16,139,139))
        } finally { $rule.Dispose() }
    }
} finally { $logo.Dispose() }
Write-Host 'Generated WinArchiveFSPro installer artwork'
