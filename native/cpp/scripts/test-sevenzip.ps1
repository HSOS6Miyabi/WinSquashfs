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
$cache=Join-Path $root "artifacts/7zip-test/$Architecture"
New-Item -ItemType Directory -Path $cache -Force | Out-Null
$installer=Join-Path $cache $asset
function Test-Installer([string]$Path) {
    (Test-Path -LiteralPath $Path -PathType Leaf) -and ((Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash -eq $hash)
}
if (!(Test-Installer $installer)) {
    Remove-Item -LiteralPath $installer -Force -ErrorAction SilentlyContinue
    $partial="$installer.download"
    $urls=@("https://github.com/ip7z/7zip/releases/download/26.00/$asset","https://www.7-zip.org/a/$asset")
    for($attempt=1;$attempt -le 4;$attempt++){
        foreach($url in $urls){
            $fresh="$url`?download=1&nonce=$([guid]::NewGuid().ToString('N'))"
            try {
                & curl.exe --fail --location --connect-timeout 20 --max-time 60 --silent --show-error --output $partial $fresh
                if($LASTEXITCODE){throw "Download exited with code $LASTEXITCODE"}
                if(!(Test-Installer $partial)){throw '7-Zip checksum mismatch'}
                Move-Item -LiteralPath $partial -Destination $installer -Force
                break
            } catch {
                Remove-Item -LiteralPath $partial -Force -ErrorAction SilentlyContinue
                Write-Warning "7-Zip download attempt $attempt from $url failed: $($_.Exception.Message)"
            }
        }
        if(Test-Installer $installer){break}
        if($attempt -lt 4){Start-Sleep -Seconds (2*$attempt)}
    }
}
if(!(Test-Installer $installer)){throw 'Missing or invalid 7-Zip installer'}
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
$remote=Join-Path (Split-Path -Parent $Cli) 'remote_protocol_tests.exe'
if(!(Test-Path $remote)){throw 'Remote archive test executable not found'}
& python "$root/native/cpp/tests/remote_webdav.py" $remote --spanned
if($LASTEXITCODE){throw 'Remote spanned archive tests failed'}
