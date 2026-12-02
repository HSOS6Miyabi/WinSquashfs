# SPDX-License-Identifier: GPL-3.0-only
param([Parameter(Mandatory=$true)][string]$Setup)

$ErrorActionPreference='Stop'
$Setup=(Resolve-Path $Setup).Path
$props=[xml](Get-Content (Join-Path (Split-Path -Parent $PSScriptRoot) 'Directory.Build.props') -Raw)
$currentVersion=[version]$props.Project.PropertyGroup.Version
if($currentVersion -le [version]'0.2.2'){throw 'Current product version must be newer than v0.2.2 for this upgrade test'}
$root=Join-Path $env:TEMP ('ArchiveFSCurrentUpgrade-'+[guid]::NewGuid().ToString('N'))
$previous=Join-Path $root 'WinArchiveFSPro-Setup-v0.2.2-x64.exe'
$settings=Join-Path $env:LOCALAPPDATA 'WinArchiveFSPro'
$runKey='HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
$oldAgentIds=@()

function Invoke-Installer([string]$Path) {
    $p=Start-Process $Path -ArgumentList @('/S','/LANG=1033') -Wait -PassThru
    if($p.ExitCode){throw "Installer exited with $($p.ExitCode): $Path"}
}

function Stop-InstalledAgent {
    $key=Get-ItemProperty 'HKLM:\Software\WinArchiveFSPro' -ErrorAction SilentlyContinue
    if(!$key -or !$key.InstallDir){return}
    $cli=Join-Path $key.InstallDir 'app\archivefs.exe'
    if(Test-Path $cli){& $cli unc-stop | Out-Host}
}

New-Item -ItemType Directory -Force "$root\source"|Out-Null
Remove-Item $settings -Recurse -Force -ErrorAction SilentlyContinue

try {
    Invoke-WebRequest 'https://github.com/HSOS6Miyabi/WinSquashfs/releases/download/v0.2.2/WinArchiveFSPro-Setup-x64.exe' -OutFile $previous
    $expected='8BD5EEE5F4554BAAE5A2B55E4810823667DD0C8984A2F1E99132F0382CBB780E'
    if((Get-FileHash $previous -Algorithm SHA256).Hash -ne $expected){throw 'v0.2.2 installer hash mismatch'}

    Invoke-Installer $previous
    $oldInstall=(Get-ItemProperty 'HKLM:\Software\WinArchiveFSPro').InstallDir
    $oldApp=Join-Path $oldInstall 'app'
    $oldCli=Join-Path $oldApp 'archivefs.exe'
    $oldAgent=Join-Path $oldApp 'WinArchiveFSPro.Unc.exe'
    if(!(Test-Path $oldCli) -or !(Test-Path $oldAgent)){throw 'v0.2.2 application files are missing'}

    New-Item -ItemType Directory -Force $settings|Out-Null
    New-Item $runKey -Force|Out-Null
    Set-ItemProperty $runKey WinArchiveFSProUNC ('"'+$oldAgent+'"')
    [IO.File]::WriteAllText(
        (Join-Path $settings 'unc.json'),
        (@{
            Root=$root
            Alias='upgrade-v022'
            IncludeDrives=$false
            IdleSeconds=47
            MaxIdleImages=3
            StartAtLogin=$true
            ShowTrayIcon=$false
            CacheMiB=64
            TotalCacheMiB=128
        }|ConvertTo-Json -Compress),
        [Text.UTF8Encoding]::new($false)
    )

    [IO.File]::WriteAllText("$root\source\hello.txt",'upgrade from v0.2.2',[Text.UTF8Encoding]::new($false))
    $image=Join-Path $root 'current-upgrade.squashfs'
    & $oldCli pack "$root\source" $image zstd
    if($LASTEXITCODE){throw 'v0.2.2 could not create the upgrade fixture'}
    & $oldCli unc-start
    if($LASTEXITCODE){throw 'v0.2.2 UNC agent did not start'}
    if([IO.File]::ReadAllText('\\sfs$\upgrade-v022\current-upgrade.squashfs\hello.txt') -ne 'upgrade from v0.2.2'){
        throw 'v0.2.2 UNC fixture is unavailable'
    }
    $oldAgentIds=@(
        Get-CimInstance Win32_Process |
            Where-Object {$_.ExecutablePath -and $_.ExecutablePath.Equals($oldAgent,[StringComparison]::OrdinalIgnoreCase)} |
            ForEach-Object ProcessId
    )
    if(!$oldAgentIds.Count){throw 'v0.2.2 UNC agent process was not found'}

    Invoke-Installer $Setup

    foreach($id in $oldAgentIds){
        if(Get-Process -Id $id -ErrorAction SilentlyContinue){throw "v0.2.2 UNC agent process $id remained after upgrade"}
    }

    $newInstall=(Get-ItemProperty 'HKLM:\Software\WinArchiveFSPro').InstallDir
    $registered=Get-ItemProperty 'HKLM:\Software\Microsoft\Windows\CurrentVersion\Uninstall\WinArchiveFSPro'
    if([version]$registered.DisplayVersion -ne $currentVersion){throw "Installed version $($registered.DisplayVersion) does not match $currentVersion"}
    $newApp=Join-Path $newInstall 'app'
    $newCli=Join-Path $newApp 'archivefs.exe'
    if(!(Test-Path $newCli)){throw 'Upgraded application is missing'}

    $cfg=Get-Content (Join-Path $settings 'unc.json') -Raw|ConvertFrom-Json
    if($cfg.Root -ne $root -or $cfg.Alias -ne 'upgrade-v022' -or $cfg.IncludeDrives -or
       $cfg.IdleSeconds -ne 47 -or $cfg.MaxIdleImages -ne 3 -or !$cfg.StartAtLogin){
        throw 'v0.2.2 UNC settings were not preserved'
    }
    $startup=(Get-ItemProperty $runKey -ErrorAction SilentlyContinue).WinArchiveFSProUNC
    if($startup -ne ('"'+(Join-Path $newApp 'WinArchiveFSPro.Unc.exe')+'"')){throw 'UNC startup command was not refreshed'}

    & $newCli unc-start
    if($LASTEXITCODE){throw 'Upgraded UNC agent did not start'}
    if([IO.File]::ReadAllText('\\afr$\upgrade-v022\current-upgrade.squashfs\hello.txt') -ne 'upgrade from v0.2.2'){
        throw 'Read-only UNC namespace did not work after upgrade'
    }
    if([IO.File]::Exists('\\sfs$\upgrade-v022\current-upgrade.squashfs\hello.txt')){
        throw 'Retired v0.2.2 UNC namespace remained accessible after upgrade'
    }
    & $newCli unc-stop
    if($LASTEXITCODE){throw 'Upgraded UNC agent did not stop'}

    $uninstaller=Join-Path $newInstall 'Uninstall.exe'
    $p=Start-Process $uninstaller -ArgumentList '/S' -Wait -PassThru
    if($p.ExitCode){throw "Uninstaller exited with $($p.ExitCode)"}
    if(Test-Path 'HKLM:\Software\WinArchiveFSPro'){throw 'Product registration remains after uninstall'}
    if((Get-ItemProperty $runKey -ErrorAction SilentlyContinue).WinArchiveFSProUNC){
        throw 'UNC login startup remains after uninstall'
    }
    Write-Host 'PASS upgrade from v0.2.2, preserved settings, stopped the previous agent, retired sfs$, switched to afr$ and uninstalled cleanly'
}
finally {
    try {Stop-InstalledAgent}catch {}
    $key=Get-ItemProperty 'HKLM:\Software\WinArchiveFSPro' -ErrorAction SilentlyContinue
    if($key -and $key.InstallDir){
        $uninstaller=Join-Path $key.InstallDir 'Uninstall.exe'
        if(Test-Path $uninstaller){Start-Process $uninstaller -ArgumentList '/S' -Wait|Out-Null}
    }
    Remove-Item $settings -Recurse -Force -ErrorAction SilentlyContinue
    Remove-Item $root -Recurse -Force -ErrorAction SilentlyContinue
}
