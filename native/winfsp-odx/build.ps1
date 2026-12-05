# SPDX-License-Identifier: GPL-3.0-only
[CmdletBinding()]
param([Parameter(Mandatory)][string]$Source,
      [Parameter(Mandatory)][string]$KitRoot,
      [ValidateSet('x64','x86','arm64')][string]$Architecture='arm64',
      [string]$KitVersion,
      [Parameter(Mandatory)][string]$OutputDirectory,[switch]$Trace)
$ErrorActionPreference='Stop'
$Source=(Resolve-Path $Source).Path
$KitRoot=(Resolve-Path $KitRoot).Path
$OutputDirectory=[IO.Path]::GetFullPath($OutputDirectory)
New-Item -ItemType Directory -Force $OutputDirectory|Out-Null
function Find-KitFile([string]$name,[string]$suffix){
    $file=Get-ChildItem -LiteralPath $KitRoot -Filter $name -Recurse -File |
        Where-Object {$_.FullName.EndsWith($suffix,[StringComparison]::OrdinalIgnoreCase) -and
            (!$KitVersion -or $_.FullName -like "*\$KitVersion\*")} |
        Sort-Object FullName -Descending | Select-Object -First 1
    if(!$file){throw "Missing WDK component $suffix"}
    $file.Directory.FullName
}
$libs=Find-KitFile ntoskrnl.lib "\km\$Architecture\ntoskrnl.lib"
if(!$KitVersion){$KitVersion=(Get-Item -LiteralPath $libs).Parent.Parent.Name}
$km=Find-KitFile ntifs.h '\km\ntifs.h'
$shared=Find-KitFile ntdef.h '\shared\ntdef.h'
$archDefines=@{
    x64=@('/D_AMD64_','/DAMD64','/D_WIN64')
    x86=@('/D_X86_=1','/Di386=1','/DSTD_CALL')
    arm64=@('/D_ARM64_','/DARM64','/D_WIN64')
}[$Architecture]
$machine=@{x64='X64';x86='X86';arm64='ARM64'}[$Architecture]
$entry=if($Architecture -eq 'x86'){'GsDriverEntry@8'}else{'GsDriverEntry'}
$archSuffix=@{x64='x64';x86='x86';arm64='a64'}[$Architecture]
$driver=Join-Path $OutputDirectory "winfsp-$archSuffix.sys"
Write-Host "Building WinFsp ODX kernel for $Architecture with WDK $KitVersion"
$project=Join-Path $Source 'build/VStudio/winfsp_sys.vcxproj'
[xml]$xml=Get-Content -LiteralPath $project -Raw
$files=$xml.SelectNodes("//*[local-name()='ClCompile' and @Include]") |
    ForEach-Object {[IO.Path]::GetFullPath((Join-Path (Split-Path $project) $_.Include))}
$objects=@()
foreach($file in $files){
    if(!(Test-Path -LiteralPath $file)){throw "Missing WinFsp source $file"}
    $obj=Join-Path $OutputDirectory ((Split-Path $file -Leaf)+'.obj')
    $arguments=@('/nologo','/c','/TC','/kernel','/GS','/Zl','/O2','/Oi','/W3',
        '/D_KERNEL_MODE','/DNTDDI_VERSION=0x0A000006',
        '/D_WIN32_WINNT=0x0A00','/DWINVER=0x0A00','/DPOOL_NX_OPTIN=1','/Gz',
        '/Dtry=__try','/Dexcept=__except','/Dfinally=__finally','/Dleave=__leave',
        "/I$km","/I$shared","/I$km/crt","/I$Source/src","/I$Source/inc","/I$Source/opt/fsext/inc","/Fo$obj",$file)+$archDefines
    if($Trace){$arguments+='/DARCHIVEFS_ODX_TEST_TRACE=1'}
    & cl.exe @arguments
    if($LASTEXITCODE){throw "WinFsp compilation failed: $file"}
    $objects+=$obj
}
$bufferOverflow=if($Architecture -eq 'x86'){'BufferOverflowK.lib'}else{'BufferOverflowFastFailK.lib'}
$libNames=@('ntoskrnl.lib','hal.lib',$bufferOverflow,'libcntpr.lib','cng.lib','wdmsec.lib','fltmgr.lib')
$inputs=$libNames|ForEach-Object{Join-Path $libs $_}
foreach($input in $inputs){if(!(Test-Path -LiteralPath $input)){throw "Missing WDK library $input"}}
& link.exe /nologo /driver /subsystem:native,10.0 /nodefaultlib /dynamicbase /nxcompat /integritycheck /opt:ref /opt:icf "/machine:$machine" "/entry:$entry" "/out:$driver" @objects @inputs
if($LASTEXITCODE){throw 'WinFsp kernel link failed'}
$headers=& dumpbin.exe /headers $driver | Out-String
if($LASTEXITCODE){throw 'WinFsp kernel PE inspection failed'}
$expected=@{x64='8664';x86='14C';arm64='AA64'}[$Architecture]
if($headers -notmatch "(?im)^\s*$expected\s+machine" -or $headers -notmatch '(?im)\bNative\b'){
    throw "Unexpected WinFsp kernel PE architecture or subsystem: $Architecture"
}
Write-Host $headers
Write-Host "PASS unsigned WinFsp ODX kernel build for $Architecture"
