# SPDX-License-Identifier: GPL-3.0-only
$ErrorActionPreference='Stop'
$repo=Split-Path -Parent $PSScriptRoot
$root=Join-Path $env:TEMP ('ArchiveFS setup test '+[guid]::NewGuid().ToString('N'))
$fixture=Join-Path $repo ('installer-recovery-'+[guid]::NewGuid().ToString('N'))
$explorerFixture=Join-Path $repo ('installer-explorer-'+[guid]::NewGuid().ToString('N'))
$installation=Join-Path $root 'custom installation'
$app=Join-Path $installation 'app'
$dist=Join-Path $root 'distribution'
$taskName='WinArchiveFSPro-CompleteSetup-x64'
$stageRoot=Join-Path ([Environment]::GetFolderPath([Environment+SpecialFolder]::ProgramFiles)) 'WinArchiveFSPro.Setup-x64'
$ps=Join-Path $env:WINDIR 'System32\WindowsPowerShell\v1.0\powershell.exe'
$key='HKLM:\Software\Microsoft\Windows\CurrentVersion\Uninstall\WinArchiveFSPro'
$lock=$null
function Invoke-Process([string]$path,[string]$arguments,[int]$expected){
    $process=Start-Process -FilePath $path -ArgumentList $arguments -PassThru -Wait
    try{
        if($process.ExitCode -ne $expected){
            foreach($name in @('stop','files','resume')){
                $log=Join-Path $env:TEMP "WinArchiveFSPro-setup-$name.log"
                if(Test-Path -LiteralPath $log){Get-Content -LiteralPath $log | Select-Object -Last 80 | Write-Host}
            }
            throw "$path returned $($process.ExitCode); expected $expected"
        }
    }finally{$process.Dispose()}
}
function Get-PendingTask{
    Get-ScheduledTask -TaskName $taskName -TaskPath '\' -ErrorAction SilentlyContinue
}
function Assert-NoPendingSetup{
    if(Get-PendingTask){throw 'Deferred installation task remains registered'}
    if(Test-Path -LiteralPath $stageRoot){throw 'Deferred installation files remain'}
}
function Assert-Version([string]$version){
    $actual=(Get-ItemProperty -LiteralPath $key).DisplayVersion
    if($actual -ne $version){throw "Registered version is $actual; expected $version"}
}
function Assert-File([string]$expected){
    if([IO.File]::ReadAllText((Join-Path $app 'payload.dat')) -ne $expected){throw 'Unexpected installed payload'}
}
function Build-Setup([string]$directory,[string]$version,[string]$content){
    $out=Join-Path $root "setup-$version.exe"
    [IO.File]::WriteAllText((Join-Path $dist 'payload.dat'),$content)
    foreach($old in Get-ChildItem -LiteralPath $dist -Filter 'winsqfs-shell-*.dll' -File){Remove-Item -LiteralPath $old.FullName}
    [IO.File]::WriteAllText((Join-Path $dist "winsqfs-shell-$version.dll"),'fixture shell')
    & $nsis "/DPRODUCT_VERSION=$version" "/DWINFSP_MIN_VERSION=$runtime.0" "/DDIST_DIR=$dist" "/DSETUP_OUTPUT=$out" (Join-Path $directory 'WinArchiveFSPro.nsi') | Out-Host
    if($LASTEXITCODE -ne 0 -or !(Test-Path -LiteralPath $out)){throw 'Fixture installer build failed'}
    return $out
}
try{
    if(Test-Path -LiteralPath $key){throw 'Installer recovery test requires an isolated Windows runner'}
    Assert-NoPendingSetup
    $null=New-Item -ItemType Directory -Force $root,$dist
    Copy-Item -LiteralPath (Join-Path $repo 'installer') -Destination $fixture -Recurse
    # Exercise the real NSIS recovery branches with a deterministic stop-helper failure.
    Set-Content -LiteralPath (Join-Path $fixture 'stop-instances.ps1') -Value 'exit 1' -Encoding ASCII
    $runtime=([xml](Get-Content -LiteralPath (Join-Path $repo 'Directory.Build.props') -Raw)).Project.PropertyGroup.WinFspRuntimeVersion
    $nsis=& (Join-Path $repo 'scripts/install-nsis.ps1')
    if(!(Test-Path -LiteralPath $nsis -PathType Leaf)){throw 'NSIS compiler unavailable'}
    Add-Type -TypeDefinition @'
using System;
using System.IO;
public static class InstallerTestApplication {
    public static int Main(string[] args) {
        if (Array.IndexOf(args, "mount-menu") >= 0)
            File.WriteAllText(Path.Combine(AppDomain.CurrentDomain.BaseDirectory, "mount-menu-test.log"), String.Join(" ", args));
        return 0;
    }
}
'@ -OutputAssembly (Join-Path $dist 'archivefs.exe') -OutputType ConsoleApplication
    Copy-Item -LiteralPath (Join-Path $dist 'archivefs.exe') -Destination (Join-Path $dist 'WinArchiveFSPro.exe')
    Copy-Item -LiteralPath (Join-Path $dist 'archivefs.exe') -Destination (Join-Path $dist 'WinArchiveFSPro.Unc.exe')
    $original=Build-Setup (Join-Path $repo 'installer') '1.0.0' 'old data'
    $upgrade=Build-Setup $fixture '1.0.1' 'new data'
    Invoke-Process $original "/S /LANG=1033 /MOUNTMENU=0 /D=$installation" 0
    Assert-Version '1.0.0'
    Assert-File 'old data'
    # A stop failure alone must not prevent a writable upgrade.
    Invoke-Process $upgrade '/S /LANG=1033 /MOUNTMENU=0' 0
    Assert-Version '1.0.1'
    Assert-File 'new data'
    Assert-NoPendingSetup
    Write-Host 'PASS installer continues after the stop helper fails'

    $shellKey='HKLM:\Software\Classes\CLSID\{9B20352F-1BC4-48E6-AE3B-146F32657DA9}\InprocServer32'
    $shell=(Get-Item -LiteralPath $shellKey).GetValue('')
    $lock=[IO.File]::Open($shell,'Open','Read','Read')
    Invoke-Process $upgrade '/S /LANG=1033 /MOUNTMENU=0' 0
    if((Get-Item -LiteralPath $shellKey).GetValue('') -eq $shell){throw 'The installer reused an occupied shell DLL'}
    Assert-NoPendingSetup
    $lock.Dispose();$lock=$null
    Write-Host 'PASS a locked superseded Explorer extension does not require deferred installation'

    # Simulate an eligible Explorer lock to exercise the actual NSIS decision branches.
    Copy-Item -LiteralPath (Join-Path $repo 'installer') -Destination $explorerFixture -Recurse
    $helper=Join-Path $explorerFixture 'install-payload.ps1'
    $source=Get-Content -LiteralPath $helper -Raw
    $marker='$ErrorActionPreference=''Stop'''
    if(!$source.Contains($marker)){throw 'Cannot instrument the payload fixture'}
    $source=$source.Replace($marker,"if(!"+'$RestartExplorer'+"){exit 3011}"+[Environment]::NewLine+$marker)
    Set-Content -LiteralPath $helper -Value $source -Encoding UTF8
    $explorerUpgrade=Build-Setup $explorerFixture '1.0.2' 'explorer recovery'
    Invoke-Process $explorerUpgrade '/S /LANG=1033 /MOUNTMENU=0' 3010
    Assert-Version '1.0.1'
    Assert-File 'new data'
    if(!(Get-PendingTask)){throw 'Declining Explorer restart did not schedule a deferred installation'}
    Invoke-Process $explorerUpgrade '/S /LANG=1033 /MOUNTMENU=0 /RESTARTEXPLORER=1' 0
    Assert-Version '1.0.2'
    Assert-File 'explorer recovery'
    Assert-NoPendingSetup
    Write-Host 'PASS Explorer restart consent, retry and deferred fallback'


    # Install a previous generation, then simulate a locked changed file.
    Invoke-Process $original '/S /LANG=1033 /MOUNTMENU=0' 0
    $shellKey='HKLM:\Software\Classes\CLSID\{9B20352F-1BC4-48E6-AE3B-146F32657DA9}\InprocServer32'
    $oldShell=(Get-Item -LiteralPath $shellKey).GetValue('')
    $lock=[IO.File]::Open((Join-Path $app 'payload.dat'),'Open','Read','Read')
    Invoke-Process $upgrade '/S /LANG=2052 /MOUNTMENU=1' 3010
    Assert-Version '1.0.0'
    Assert-File 'old data'
    if((Get-Item -LiteralPath $shellKey).GetValue('') -ne $oldShell -or !(Test-Path -LiteralPath $oldShell)){
        throw 'The active shell extension was changed before deferred installation'
    }
    $task=Get-PendingTask
    if(!$task -or $task.Principal.RunLevel -ne 'Highest' -or
        $task.Triggers[0].CimClass.CimClassName -ne 'MSFT_TaskLogonTrigger'){
        throw 'The administrator logon task was not registered correctly'
    }
    $stage=@(Get-ChildItem -LiteralPath $stageRoot -Directory)
    if($stage.Count -ne 1){throw 'Expected one staged installer'}
    $request=Get-Content -LiteralPath (Join-Path $stage[0].FullName 'request.json') -Raw | ConvertFrom-Json
    $registeredDirectory=(Get-ItemProperty -LiteralPath 'HKLM:\Software\WinArchiveFSPro').InstallDir
    if($request.InstallDirectory -ne [IO.Path]::GetFullPath($registeredDirectory) -or $request.Language -ne '2052' -or $request.MountMenu -ne '1'){
        throw "Deferred installation options were not preserved: $($request | ConvertTo-Json -Compress); registered directory: $registeredDirectory"
    }
    if((Get-FileHash -LiteralPath (Join-Path $stage[0].FullName 'setup.exe')).Hash -ne (Get-FileHash -LiteralPath $upgrade).Hash){
        throw 'Staged installer does not match the original'
    }
    $acl=Get-Acl -LiteralPath $stageRoot
    if(!$acl.AreAccessRulesProtected){throw 'Staged installer inherits external access permissions'}
    $lock.Dispose();$lock=$null
    # Execute exactly the action registered with Task Scheduler, without rebooting the CI runner.
    $action=$task.Actions[0]
    Invoke-Process $action.Execute $action.Arguments 0
    Assert-Version '1.0.1'
    Assert-File 'new data'
    if([IO.File]::ReadAllText((Join-Path $app 'mount-menu-test.log')) -ne '--lang zh-CN mount-menu enable'){
        throw 'Explorer integration options were not applied during resumed installation'
    }
    Assert-NoPendingSetup
    Write-Host 'PASS deferred upgrade, preserved options and complete installation after file unlock'

    # A successful manual retry must cancel the scheduled copy.
    [IO.File]::WriteAllText((Join-Path $app 'payload.dat'),'modified')
    $lock=[IO.File]::Open((Join-Path $app 'payload.dat'),'Open','Read','Read')
    Invoke-Process $upgrade '/S /LANG=1033 /MOUNTMENU=0' 3010
    $lock.Dispose();$lock=$null
    Invoke-Process $upgrade '/S /LANG=1033 /MOUNTMENU=0' 0
    Assert-NoPendingSetup
    Assert-File 'new data'
    Write-Host 'PASS manual retry cancels a pending upgrade'

    # Uninstallation must prevent a staged upgrade from reinstalling the product.
    [IO.File]::WriteAllText((Join-Path $app 'payload.dat'),'modified')
    $lock=[IO.File]::Open((Join-Path $app 'payload.dat'),'Open','Read','Read')
    Invoke-Process $upgrade '/S /LANG=1033 /MOUNTMENU=0' 3010
    $lock.Dispose();$lock=$null
    Invoke-Process (Join-Path $installation 'Uninstall.exe') '/S' 0
    Assert-NoPendingSetup
    if(Test-Path -LiteralPath $key){throw 'Product registration survived uninstallation'}
    Write-Host 'PASS uninstallation cancels a pending upgrade'
}finally{
    if($lock){$lock.Dispose()}
    try{
        if(Test-Path -LiteralPath $stageRoot){
            & $ps -NoLogo -NoProfile -NonInteractive -ExecutionPolicy Bypass -File (Join-Path $repo 'installer/deferred-install.ps1') -Mode Cancel -Architecture x64
        }
        $uninstaller=Join-Path $installation 'Uninstall.exe'
        if(Test-Path -LiteralPath $uninstaller){Start-Process $uninstaller -ArgumentList '/S' -Wait}
    }finally{
        Remove-Item -LiteralPath $root,$fixture,$explorerFixture -Recurse -Force -ErrorAction SilentlyContinue
    }
}
