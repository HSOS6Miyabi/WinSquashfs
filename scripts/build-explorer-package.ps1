# SPDX-License-Identifier: GPL-3.0-only
[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$AppDirectory,
    [Parameter(Mandatory=$true)][ValidateSet('x64','arm64')][string]$Architecture,
    [Parameter(Mandatory=$true)][string]$CertificateThumbprint,
    [Parameter(Mandatory=$true)][string]$Output,
    [switch]$DevelopmentCertificate
)
$ErrorActionPreference='Stop'
$root=(Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$app=(Resolve-Path -LiteralPath $AppDirectory).Path
$outputPath=[IO.Path]::GetFullPath($Output)
$thumb=($CertificateThumbprint -replace '\s','').ToUpperInvariant()
if($thumb -notmatch '^[0-9A-F]{40}$'){throw 'Invalid signing certificate thumbprint'}
$cert=Get-Item -LiteralPath "Cert:\CurrentUser\My\$thumb"
if(!$cert.HasPrivateKey -or $cert.NotAfter -le (Get-Date)){throw 'Signing certificate is unavailable or expired'}
$version=([xml](Get-Content (Join-Path $root 'Directory.Build.props') -Raw)).Project.PropertyGroup.Version
$makeappx=(Get-Command makeappx.exe -ErrorAction Stop).Source
$signtool=(Get-Command signtool.exe -ErrorAction Stop).Source
$stage=Join-Path ([IO.Path]::GetTempPath()) ('ArchiveFSExplorerPackage-'+[guid]::NewGuid().ToString('N'))
try{
    New-Item -ItemType Directory -Path "$stage\Assets" -Force|Out-Null
    foreach($file in @('WinArchiveFSPro.Explorer.exe','WinArchiveFSPro.ExplorerCommand.dll')){
        $path=Join-Path $app $file
        $stream=[IO.File]::OpenRead($path)
        try{
            $reader=[IO.BinaryReader]::new($stream)
            if($reader.ReadUInt16() -ne 0x5a4d){throw "Invalid PE image: $path"}
            $stream.Position=60;$stream.Position=$reader.ReadUInt32()
            $machine=@{x64=0x8664;arm64=0xaa64}[$Architecture]
            if($reader.ReadUInt32() -ne 0x4550 -or $reader.ReadUInt16() -ne $machine){throw "Incorrect architecture: $path"}
        }finally{$stream.Dispose()}
        Copy-Item -LiteralPath $path -Destination $stage
    }
    Add-Type -AssemblyName System.Drawing
    $ico=[IO.File]::ReadAllBytes((Join-Path $app 'Assets\app-icon.ico'))
    if($ico.Length -lt 6 -or [BitConverter]::ToUInt16($ico,0) -ne 0 -or [BitConverter]::ToUInt16($ico,2) -ne 1){
        throw 'Invalid application icon'
    }
    $frameCount=[BitConverter]::ToUInt16($ico,4)
    $directoryEnd=6+16*$frameCount
    if(!$frameCount -or $directoryEnd -gt $ico.Length){throw 'Invalid application icon directory'}
    $png=$null
    $best=0
    for($i=0;$i -lt $frameCount;$i++){
        $entry=6+16*$i
        $width=if($ico[$entry]){[int]$ico[$entry]}else{256}
        $height=if($ico[$entry+1]){[int]$ico[$entry+1]}else{256}
        $length=[long][BitConverter]::ToUInt32($ico,$entry+8)
        $offset=[long][BitConverter]::ToUInt32($ico,$entry+12)
        if($offset -lt $directoryEnd -or $length -lt 8 -or $offset+$length -gt $ico.Length){throw 'Invalid icon frame bounds'}
        if($width -ne $height -or $width -le $best -or
           [BitConverter]::ToString($ico,[int]$offset,8) -ne '89-50-4E-47-0D-0A-1A-0A'){continue}
        $png=New-Object byte[] ([int]$length)
        [Buffer]::BlockCopy($ico,[int]$offset,$png,0,[int]$length)
        $best=$width
    }
    if(!$png -or $best -lt 150){throw 'Application icon requires a PNG frame of at least 150 pixels'}
    $pngStream=[IO.MemoryStream]::new($png,$false)
    try{
        $image=[Drawing.Image]::FromStream($pngStream,$true,$true)
        try{
            if($image.Width -ne $best -or $image.Height -ne $best){throw 'Icon PNG frame dimensions differ from its directory entry'}
            foreach($logo in @{StoreLogo=50;Square150x150Logo=150;Square44x44Logo=44}.GetEnumerator()){
                $size=[int]$logo.Value
                $bitmap=[Drawing.Bitmap]::new($size,$size,[Drawing.Imaging.PixelFormat]::Format32bppArgb)
                $graphics=[Drawing.Graphics]::FromImage($bitmap)
                try{
                    $graphics.Clear([Drawing.Color]::Transparent)
                    $graphics.InterpolationMode=[Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
                    $graphics.DrawImage($image,0,0,$size,$size)
                    $bitmap.Save((Join-Path "$stage\Assets" ($logo.Key+'.png')),[Drawing.Imaging.ImageFormat]::Png)
                }finally{$graphics.Dispose();$bitmap.Dispose()}
            }
        }finally{$image.Dispose()}
    }finally{$pngStream.Dispose()}
    Write-Host "PASS MSIX logo generation from $best-pixel PNG icon frame"
    $nsi=Get-Content (Join-Path $root 'installer\WinArchiveFSPro.nsi') -Raw
    $extensions=@([regex]::Matches($nsi,'!insertmacro RegisterExtension "([^"]+)" [01]')|ForEach-Object {$_.Groups[1].Value})
    $header=Get-Content (Join-Path $root 'native\cpp\mount_formats.hpp') -Raw
    $native=@([regex]::Matches($header,'L"(\.[A-Za-z0-9]+)"')|ForEach-Object {$_.Groups[1].Value})
    if(!$extensions.Count -or ($extensions -join ',') -ne ($native -join ',')){throw 'Mount format registrations differ'}
    $types=foreach($ext in $extensions){
        '            <desktop4:ItemType Type="'+$ext+'"><desktop4:Verb Id="Mount'+$ext.Substring(1)+'" Clsid="85452db8-bebe-4aa8-8fef-91ae433c5e76"/></desktop4:ItemType>'
    }
    $manifest=Get-Content (Join-Path $root 'installer\Explorer.AppxManifest.xml') -Raw
    $manifest=$manifest.Replace('@PUBLISHER@',[Security.SecurityElement]::Escape($cert.Subject))
    $manifest=$manifest.Replace('@VERSION@',"$version.0").Replace('@ARCH@',$Architecture)
    $manifest=$manifest.Replace('@ITEMTYPES@',($types -join [Environment]::NewLine))
    [xml]$xml=$manifest
    [IO.File]::WriteAllText("$stage\AppxManifest.xml",$manifest,[Text.UTF8Encoding]::new($false))
    New-Item -ItemType Directory -Force (Split-Path -Parent $outputPath)|Out-Null
    & $makeappx pack /o /d $stage /p $outputPath
    if($LASTEXITCODE){throw "MakeAppx failed: $LASTEXITCODE"}
    $signArgs=@('sign','/sha1',$thumb,'/fd','SHA256')
    if(!$DevelopmentCertificate){$signArgs+=@('/tr','http://timestamp.digicert.com','/td','SHA256')}
    & $signtool @signArgs $outputPath
    if($LASTEXITCODE){throw "MSIX signing failed: $LASTEXITCODE"}
    & $signtool verify /pa /v $outputPath
    if($LASTEXITCODE){throw "MSIX signature verification failed: $LASTEXITCODE"}
    Write-Host "PASS signed Explorer package $Architecture ($($extensions.Count) file types)"
}finally{
    Remove-Item -LiteralPath $stage -Recurse -Force -ErrorAction SilentlyContinue
}
