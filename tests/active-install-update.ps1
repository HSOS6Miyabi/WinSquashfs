# SPDX-License-Identifier: GPL-3.0-only
param(
    [Parameter(Mandatory=$true)][string]$Setup,
    [Parameter(Mandatory=$true)][string]$InstallDirectory,
    [Parameter(Mandatory=$true)][string]$Distribution,
    [ValidateSet('Registry32','Registry64')][string]$RegistryView='Registry64'
)
$ErrorActionPreference='Stop'
$Setup=(Resolve-Path $Setup).Path
$app=(Resolve-Path (Join-Path $InstallDirectory 'app')).Path
$Distribution=(Resolve-Path $Distribution).Path
$registry=[Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::LocalMachine,[Microsoft.Win32.RegistryView]$RegistryView)
$testRoot=Join-Path $env:TEMP ('ArchiveFSActiveUpdate-'+[guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Force "$testRoot\source"|Out-Null
$processes=@()
$lock=$null
$secondLock=$null
function Invoke-Setup([string]$exe,[string[]]$arguments){
    $proc=Start-Process -FilePath $exe -ArgumentList $arguments -PassThru
    try{
        if(!$proc.WaitForExit(240000)){$proc.Kill();throw "Installer timed out: $exe"}
        if($proc.ExitCode){throw "Installer returned $($proc.ExitCode): $exe"}
    }finally{$proc.Dispose()}
}
function Get-RegisteredShell {
    $values=foreach($id in @('{9B20352F-1BC4-48E6-AE3B-146F32657DA9}','{57AB2C11-7881-46EB-9AF8-33194EDF6071}','{A0BD4E92-67D5-4F50-9DC7-A1618DE82A63}')){
        $key=$registry.OpenSubKey("Software\Classes\CLSID\$id\InprocServer32")
        if(!$key){throw "Missing shell handler $id"}
        try{$key.GetValue('')}finally{$key.Dispose()}
    }
    if(@($values|Select-Object -Unique).Count -ne 1){throw 'Shell handlers refer to different DLL generations'}
    if(!(Test-Path -LiteralPath $values[0] -PathType Leaf)){throw 'Registered shell library is missing'}
    return [string]$values[0]
}
function Start-ActiveGui {
    $gui=Start-Process -FilePath (Join-Path $app 'WinArchiveFSPro.exe') -PassThru
    $deadline=[DateTime]::UtcNow.AddSeconds(30)
    do{
        $gui.Refresh()
        if($gui.HasExited){throw 'Installed GUI exited unexpectedly'}
        if($gui.MainWindowHandle -ne [IntPtr]::Zero){return $gui}
        Start-Sleep -Milliseconds 250
    }while([DateTime]::UtcNow -lt $deadline)
    $gui.Kill()
    throw 'Installed GUI did not create a window'
}
function Assert-Stopped($proc){
    if(!$proc.WaitForExit(15000)){throw "Product process $($proc.Id) survived installation or uninstallation"}
}
try{
    [IO.File]::WriteAllText("$testRoot\source\hello.txt",'active installer regression')
    $cli=Join-Path $app 'archivefs.exe'
    $image=Join-Path $testRoot 'test.squashfs'
    & $cli pack "$testRoot\source" $image zstd
    if($LASTEXITCODE){throw 'Could not create mounted update test archive'}
    $original=Get-RegisteredShell
    $reference=@(Get-ChildItem -LiteralPath $Distribution -Filter 'winsqfs-shell-*.dll' -File)
    if($reference.Count -ne 1){throw 'Expected one packaged shell library'}
    $hash=(Get-FileHash -LiteralPath $reference[0].FullName -Algorithm SHA256).Hash
    if((Get-FileHash -LiteralPath $original -Algorithm SHA256).Hash -ne $hash){throw 'Installed shell library has unexpected contents'}
    # Deny write/delete sharing to reproduce an in-use in-process extension
    # without terminating Explorer or relying on its COM cache lifetime.
    $lock=[IO.File]::Open($original,[IO.FileMode]::Open,[IO.FileAccess]::Read,[IO.FileShare]::Read)
    $gui=Start-ActiveGui
    $processes+=@($gui)
    $stdout=Join-Path $testRoot 'mount.out'
    $mount=Start-Process -FilePath $cli -ArgumentList @('mount',('"'+$image+'"')) -RedirectStandardOutput $stdout -PassThru -WindowStyle Hidden
    $processes+=@($mount)
    $drive=$null
    $deadline=[DateTime]::UtcNow.AddSeconds(30)
    do{
        if($mount.HasExited){throw 'Mount process exited before reinstall'}
        if(Test-Path $stdout){
            $line=Get-Content $stdout -TotalCount 1 -ErrorAction SilentlyContinue
            if($line -match '^[A-Za-z]:\\?$'){$drive=$line.TrimEnd('\')+'\'}
        }
        if($drive -and [IO.File]::Exists($drive+'hello.txt')){break}
        Start-Sleep -Milliseconds 250
    }while([DateTime]::UtcNow -lt $deadline)
    if(!$drive -or ![IO.File]::Exists($drive+'hello.txt')){throw 'Mounted test archive is unavailable'}
    & $cli unc-start
    if($LASTEXITCODE){throw 'Cannot start installed UNC agent'}
    $agents=@(Get-CimInstance Win32_Process | Where-Object {$_.ExecutablePath -eq (Join-Path $app 'WinArchiveFSPro.Unc.exe')} | ForEach-Object {Get-Process -Id $_.ProcessId})
    if(!$agents.Count){throw 'UNC agent process is missing'}
    $processes+=@($agents)
    Invoke-Setup $Setup @('/S','/LANG=1033')
    foreach($proc in $processes){Assert-Stopped $proc}
    if([IO.Directory]::Exists($drive)){throw 'Mounted drive survived the update'}
    $updated=Get-RegisteredShell
    if($original -eq $updated){throw 'Reinstallation reused the locked shell DLL'}
    if((Get-FileHash -LiteralPath $updated -Algorithm SHA256).Hash -ne $hash){throw 'New shell DLL does not match packaged contents'}
    if(!$lock.CanRead){throw 'Original shell lock unexpectedly released'}
    $lock.Dispose();$lock=$null
    Write-Host 'PASS same-version reinstall with running GUI, UNC agent, mounted volume and locked shell DLL'
    # Leave the application open and the new shell extension locked during uninstall.
    $secondLock=[IO.File]::Open($updated,[IO.FileMode]::Open,[IO.FileAccess]::Read,[IO.FileShare]::Read)
    $gui=Start-ActiveGui
    $processes+=@($gui)
    Invoke-Setup (Join-Path $InstallDirectory 'Uninstall.exe') @('/S')
    Assert-Stopped $gui
    $key=$registry.OpenSubKey('Software\WinArchiveFSPro')
    if($key){$key.Dispose();throw 'Product registry key remains after uninstall'}
    $key=$registry.OpenSubKey('Software\Classes\CLSID\{9B20352F-1BC4-48E6-AE3B-146F32657DA9}\InprocServer32')
    if($key){$key.Dispose();throw 'Shell handler remains registered after uninstall'}
    $secondLock.Dispose();$secondLock=$null
    Write-Host 'PASS uninstall with running GUI and locked shell extension'
}finally{
    if($lock){$lock.Dispose()}
    if($secondLock){$secondLock.Dispose()}
    foreach($proc in $processes){
        try{if(!$proc.HasExited){$proc.Kill();$null=$proc.WaitForExit(5000)}}catch{}
        $proc.Dispose()
    }
    $registry.Dispose()
    Remove-Item -LiteralPath $testRoot -Recurse -Force -ErrorAction SilentlyContinue
}
