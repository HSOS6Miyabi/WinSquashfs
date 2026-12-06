# SPDX-License-Identifier: GPL-3.0-only
$ErrorActionPreference='Stop'
$installer=Join-Path (Split-Path -Parent $PSScriptRoot) 'installer'
$ps=Join-Path $env:WINDIR 'System32\WindowsPowerShell\v1.0\powershell.exe'
$root=Join-Path $env:TEMP ('ArchiveFS recovery '+[guid]::NewGuid().ToString('N'))
$source=Join-Path $root 'source'
$destination=Join-Path $root 'installation\app'
$other=Join-Path $root 'installation\app-other'
$processes=@()
$locks=@()
function Invoke-Helper([string]$script,[string[]]$arguments,[int]$expected){
    & $ps -NoLogo -NoProfile -NonInteractive -ExecutionPolicy Bypass -File (Join-Path $installer $script) @arguments
    if($LASTEXITCODE -ne $expected){throw "$script returned $LASTEXITCODE; expected $expected"}
}
try{
    $null=New-Item -ItemType Directory -Force $source,$destination,$other
    foreach($name in @('archivefs.exe','WinArchiveFSPro.exe','WinArchiveFSPro.Unc.exe')){
        [IO.File]::WriteAllText((Join-Path $source $name),'new application')
        [IO.File]::WriteAllText((Join-Path $destination $name),'old application')
    }
    [IO.File]::WriteAllText((Join-Path $source 'shared.dll'),'same')
    [IO.File]::WriteAllText((Join-Path $destination 'shared.dll'),'same')
    [IO.File]::WriteAllText((Join-Path $source 'changed.dll'),'new!')
    [IO.File]::WriteAllText((Join-Path $destination 'changed.dll'),'old!')
    $locks+=@([IO.File]::Open((Join-Path $destination 'shared.dll'),'Open','Read','Read'))
    $locks+=@([IO.File]::Open((Join-Path $destination 'changed.dll'),'Open','Read','Read'))
    $argsForCopy=@('-Source',$source,'-Destination',$destination)
    Invoke-Helper 'install-payload.ps1' $argsForCopy 3010
    Invoke-Helper 'install-payload.ps1' ($argsForCopy+@('-RestartExplorer')) 3010
    if([IO.File]::ReadAllText((Join-Path $destination 'archivefs.exe')) -ne 'old application'){throw 'Application changed before deferred update'}
    $locks[1].Dispose()
    $locks[1]=[IO.File]::Open((Join-Path $destination 'changed.dll'),'Open','Read','None')
    Invoke-Helper 'install-payload.ps1' $argsForCopy 3010
    $locks[1].Dispose()
    Invoke-Helper 'install-payload.ps1' $argsForCopy 0
    if([IO.File]::ReadAllText((Join-Path $destination 'changed.dll')) -ne 'new!'){throw 'Changed file was not replaced'}
    if([IO.File]::ReadAllText((Join-Path $destination 'archivefs.exe')) -ne 'new application'){throw 'Application was not updated'}
    if([IO.File]::ReadAllText((Join-Path $destination 'shared.dll')) -ne 'same'){throw 'Identical shared file was modified'}
    $null=New-Item -ItemType Directory -Path (Join-Path $destination 'conflict')
    [IO.File]::WriteAllText((Join-Path $source 'conflict'),'file')
    Invoke-Helper 'install-payload.ps1' $argsForCopy 1
    Write-Host 'PASS locked, exclusively opened, identical and conflicting payload destinations'

    . (Join-Path $installer 'restart-explorer.ps1')
    $owner=New-Object 'ArchiveFSExplorerRestart+ProcessInfo'
    $owner.ApplicationType=4
    $owner.SessionId=1
    $owner.Restartable=$true
    $owners=[ArchiveFSExplorerRestart+ProcessInfo[]]@($owner)
    if(![ArchiveFSExplorerRestart]::CanRestart($owners,1,0)){throw 'Restartable Explorer was rejected'}
    if([ArchiveFSExplorerRestart]::CanRestart($owners,0,0) -or
        [ArchiveFSExplorerRestart]::CanRestart($owners,2,0) -or
        [ArchiveFSExplorerRestart]::CanRestart($owners,1,1)){
        throw 'Explorer restart was permitted outside the eligible session'
    }
    $owner.ApplicationType=1
    if([ArchiveFSExplorerRestart]::CanRestart([ArchiveFSExplorerRestart+ProcessInfo[]]@($owners[0],$owner),1,0)){
        throw 'Unrelated application was eligible for shutdown'
    }
    $owner.ApplicationType=4
    $owner.Restartable=$false
    if([ArchiveFSExplorerRestart]::CanRestart([ArchiveFSExplorerRestart+ProcessInfo[]]@($owner),1,0)){
        throw 'Non-restartable Explorer was eligible for shutdown'
    }
    Write-Host 'PASS Explorer restart restricted to restartable Explorer in the current interactive session'

    $ping=Join-Path $env:WINDIR 'System32\ping.exe'
    $inside=Join-Path $destination 'setup-test.exe'
    $outside=Join-Path $other 'setup-test.exe'
    Copy-Item -LiteralPath $ping -Destination $inside
    Copy-Item -LiteralPath $ping -Destination $outside
    $processes+=@(Start-Process $inside -ArgumentList '-t 127.0.0.1' -WindowStyle Hidden -PassThru)
    $processes+=@(Start-Process $outside -ArgumentList '-t 127.0.0.1' -WindowStyle Hidden -PassThru)
    Invoke-Helper 'stop-instances.ps1' @('-InstallDirectory',(Split-Path -Parent $destination)) 0
    if(!$processes[0].WaitForExit(5000)){throw 'Installed process remained active'}
    if($processes[1].HasExited){throw 'Unrelated process was terminated'}
    Write-Host 'PASS termination is restricted to the installed application directory'
}finally{
    foreach($lock in $locks){$lock.Dispose()}
    foreach($process in $processes){
        try{if(!$process.HasExited){$process.Kill();$null=$process.WaitForExit(5000)}}finally{$process.Dispose()}
    }
    Remove-Item -LiteralPath $root -Recurse -Force
}
