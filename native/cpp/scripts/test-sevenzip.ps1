# SPDX-License-Identifier: GPL-3.0-only
param([Parameter(Mandatory)][ValidateSet('x86','x64','arm64')][string]$Architecture,
      [Parameter(Mandatory)][string]$Cli)
$ErrorActionPreference='Stop'
$root=(Resolve-Path "$PSScriptRoot/../../..").Path
$Cli=(Resolve-Path $Cli).Path
$asset=@{x86='7z2600.exe';x64='7z2600-x64.exe';arm64='7z2600-arm64.exe'}[$Architecture]
$hash=@{x86='d605eb609aa67796dca7cfe26d7e28792090bb8048302d6e05ede16e8e33145c';x64='6fe18d5b3080e39678cabfa6cef12cfb25086377389b803a36a3c43236a8a82c';arm64='92fac666911336f3bbf3d99fdc48ec36fe20ac7a4200556936e61a8076ae6493'}[$Architecture]
$work=Join-Path $env:RUNNER_TEMP "archivefs-sevenzip-$Architecture"
New-Item -ItemType Directory -Path $work -Force | Out-Null
$installer=Join-Path $work $asset
$url="https://github.com/ip7z/7zip/releases/download/26.00/$asset"
& curl.exe --fail --location --retry 3 --output $installer $url
if($LASTEXITCODE){throw '7-Zip download failed'}
if((Get-FileHash $installer -Algorithm SHA256).Hash -ne $hash){throw '7-Zip checksum mismatch'}
$provider=Join-Path $work 'provider'
$p=Start-Process -FilePath $installer -ArgumentList @('/S',"/D=$provider") -Wait -PassThru
if($p.ExitCode){throw "7-Zip installation failed: $($p.ExitCode)"}
$dll=Join-Path $provider '7z.dll'
$tool=Join-Path $provider '7z.exe'
if(!(Test-Path $dll) -or !(Test-Path $tool)){throw '7-Zip provider files not found'}
$bytes=[IO.File]::ReadAllBytes($dll)
$offset=[BitConverter]::ToInt32($bytes,60)
$machine=@{x86=0x014c;x64=0x8664;arm64=0xaa64}[$Architecture]
if([BitConverter]::ToUInt16($bytes,$offset+4) -ne $machine){throw 'Incorrect 7-Zip provider architecture'}
$env:ARCHIVEFS_7ZIP_DLL=$dll
& python "$root/native/cpp/tests/advanced_archives.py" $Cli $tool
if($LASTEXITCODE){throw 'Advanced archive tests failed'}
