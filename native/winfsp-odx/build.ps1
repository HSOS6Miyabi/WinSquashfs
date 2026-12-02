# SPDX-License-Identifier: GPL-3.0-only
[CmdletBinding()]
param([Parameter(Mandatory)][string]$Source,
      [Parameter(Mandatory)][string]$KitRoot,
      [Parameter(Mandatory)][string]$OutputDirectory,[switch]$Trace)
$ErrorActionPreference='Stop'
$Source=(Resolve-Path $Source).Path
$KitRoot=(Resolve-Path $KitRoot).Path
$OutputDirectory=[IO.Path]::GetFullPath($OutputDirectory)
New-Item -ItemType Directory -Force $OutputDirectory|Out-Null
function Find-KitFile([string]$name,[string]$suffix){
    $file=Get-ChildItem -LiteralPath $KitRoot -Filter $name -Recurse -File |
        Where-Object {$_.FullName.EndsWith($suffix,[StringComparison]::OrdinalIgnoreCase)} |
        Select-Object -First 1
    if(!$file){throw "Missing WDK component $suffix"}
    $file.Directory.FullName
}
$libs=Find-KitFile ntoskrnl.lib '\km\arm64\ntoskrnl.lib'
$km=Find-KitFile ntifs.h '\km\ntifs.h'
$shared=Find-KitFile ntdef.h '\shared\ntdef.h'
$project=Join-Path $Source 'build/VStudio/winfsp_sys.vcxproj'
[xml]$xml=Get-Content -LiteralPath $project -Raw
$files=$xml.SelectNodes("//*[local-name()='ClCompile' and @Include]") |
    ForEach-Object {[IO.Path]::GetFullPath((Join-Path (Split-Path $project) $_.Include))}
$objects=@()
foreach($file in $files){
    if(!(Test-Path -LiteralPath $file)){throw "Missing WinFsp source $file"}
    $obj=Join-Path $OutputDirectory ((Split-Path $file -Leaf)+'.obj')
    $arguments=@('/nologo','/c','/TC','/kernel','/GS','/Zl','/O2','/Oi','/W3',
        '/D_ARM64_','/DARM64','/D_WIN64','/D_KERNEL_MODE','/DNTDDI_VERSION=0x0A000006',
        '/D_WIN32_WINNT=0x0A00','/DWINVER=0x0A00','/DPOOL_NX_OPTIN=1','/Gz',
        '/Dtry=__try','/Dexcept=__except','/Dfinally=__finally','/Dleave=__leave',
        "/I$km","/I$shared","/I$km/crt","/I$Source/src","/I$Source/inc","/I$Source/opt/fsext/inc","/Fo$obj",$file)
    if($Trace){$arguments+='/DARCHIVEFS_ODX_TEST_TRACE=1'}
    & cl.exe @arguments
    if($LASTEXITCODE){throw "WinFsp compilation failed: $file"}
    $objects+=$obj
}
$libNames=@('ntoskrnl.lib','hal.lib','BufferOverflowFastFailK.lib','libcntpr.lib','cng.lib','wdmsec.lib','fltmgr.lib')
$inputs=$libNames|ForEach-Object{Join-Path $libs $_}
foreach($input in $inputs){if(!(Test-Path -LiteralPath $input)){throw "Missing WDK library $input"}}
& link.exe /nologo /driver /subsystem:native,10.0 /nodefaultlib /dynamicbase /nxcompat /integritycheck /opt:ref /opt:icf /machine:ARM64 /entry:GsDriverEntry "/out:$OutputDirectory/winfsp-a64.sys" @objects @inputs
if($LASTEXITCODE){throw 'WinFsp kernel link failed'}
& dumpbin.exe /headers "$OutputDirectory/winfsp-a64.sys"
if($LASTEXITCODE){throw 'WinFsp kernel PE inspection failed'}
