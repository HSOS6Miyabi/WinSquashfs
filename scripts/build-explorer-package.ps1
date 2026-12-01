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
    # Decode the PNG frame directly, preserving its alpha channel on every host architecture.
    $ico=[IO.File]::ReadAllBytes((Join-Path $app 'Assets\app-icon.ico'))
    if($ico.Length -lt 6 -or [BitConverter]::ToUInt16($ico,0) -ne 0 -or [BitConverter]::ToUInt16($ico,2) -ne 1){throw 'Invalid ICO header'}
    $count=[BitConverter]::ToUInt16($ico,4)
    if(6+16*$count -gt $ico.Length){throw 'Truncated ICO directory'}
    $png=$null
    for($i=0;$i -lt $count;$i++){
        $entry=6+16*$i
        if($ico[$entry] -ne 0 -or $ico[$entry+1] -ne 0){continue}
        $length=[long][BitConverter]::ToUInt32($ico,$entry+8)
        $offset=[long][BitConverter]::ToUInt32($ico,$entry+12)
        if($length -lt 33 -or $offset -lt 6+16*$count -or $offset+$length -gt $ico.Length){throw 'Invalid ICO frame bounds'}
        if([BitConverter]::ToString($ico,[int]$offset,8) -ne '89-50-4E-47-0D-0A-1A-0A'){continue}
        $png=[byte[]]::new([int]$length)
        [Array]::Copy($ico,[int]$offset,$png,0,[int]$length)
        break
    }
    if(!$png){throw '256px PNG frame is missing from the application icon'}
    $stream=[IO.MemoryStream]::new($png,$false)
    try{
        $image=[Drawing.Image]::FromStream($stream,$true,$true)
        try{
            if($image.Width -ne 256 -or $image.Height -ne 256){throw 'Invalid application icon dimensions'}
            foreach($logo in @{StoreLogo=50;Square150x150Logo=150;Square44x44Logo=44}.GetEnumerator()){
                $bitmap=[Drawing.Bitmap]::new($logo.Value,$logo.Value,[Drawing.Imaging.PixelFormat]::Format32bppArgb)
                $graphics=[Drawing.Graphics]::FromImage($bitmap)
                try{
                    $graphics.Clear([Drawing.Color]::Transparent)
                    $graphics.InterpolationMode=[Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
                    $graphics.DrawImage($image,0,0,[int]$logo.Value,[int]$logo.Value)
                    $bitmap.Save((Join-Path "$stage\Assets" ($logo.Key+'.png')),[Drawing.Imaging.ImageFormat]::Png)
                }finally{$graphics.Dispose();$bitmap.Dispose()}
            }
        }finally{$image.Dispose()}
    }finally{$stream.Dispose()}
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
