# SPDX-License-Identifier: GPL-3.0-only
param(
    [Parameter(Mandatory=$true)][ValidateSet('Schedule','Resume','Cancel')][string]$Mode,
    [Parameter(Mandatory=$true)][ValidateSet('x86','x64','arm64')][string]$Architecture,
    [string]$SetupPath,
    [string]$InstallDirectory,
    [ValidateSet('1033','2052')][string]$Language='1033',
    [ValidateSet('0','1')][string]$MountMenu='1'
)
$ErrorActionPreference='Stop'
$programFiles=[Environment]::GetFolderPath([Environment+SpecialFolder]::ProgramFiles)
$root=Join-Path $programFiles "WinArchiveFSPro.Setup-$Architecture"
$taskName="WinArchiveFSPro-CompleteSetup-$Architecture"
$log=Join-Path $env:TEMP 'WinArchiveFSPro-setup-resume.log'
function Write-ResumeLog([string]$message){
    try{Add-Content -LiteralPath $log -Value ("{0:o} {1}" -f [DateTime]::UtcNow,$message)}
    catch{Write-Warning $message}
}
function Assert-NotReparsePoint([string]$path){
    if([IO.File]::GetAttributes($path) -band [IO.FileAttributes]::ReparsePoint){
        throw "Unexpected reparse point: $path"
    }
}
function Initialize-StageRoot{
    $acl=New-Object Security.AccessControl.DirectorySecurity
    $acl.SetAccessRuleProtection($true,$false)
    $admins=[Security.Principal.SecurityIdentifier]::new('S-1-5-32-544')
    $system=[Security.Principal.SecurityIdentifier]::new('S-1-5-18')
    $acl.SetOwner($admins)
    foreach($sid in @($admins,$system)){
        $rule=[Security.AccessControl.FileSystemAccessRule]::new(
            $sid,[Security.AccessControl.FileSystemRights]::FullControl,
            [Security.AccessControl.InheritanceFlags]'ContainerInherit,ObjectInherit',
            [Security.AccessControl.PropagationFlags]::None,
            [Security.AccessControl.AccessControlType]::Allow)
        $acl.AddAccessRule($rule)
    }
    if([IO.Directory]::Exists($root)){
        Assert-NotReparsePoint $root
        Set-Acl -LiteralPath $root -AclObject $acl
    }else{
        $null=[IO.Directory]::CreateDirectory($root,$acl)
    }
}
function Remove-Stages([string]$keep=''){
    if(![IO.Directory]::Exists($root)){return}
    Assert-NotReparsePoint $root
    foreach($stage in Get-ChildItem -LiteralPath $root -Directory -Force){
        if($stage.FullName -eq $keep -or $stage.Name -notmatch '^[a-f0-9]{32}$'){continue}
        Assert-NotReparsePoint $stage.FullName
        foreach($name in @('setup.exe','resume.ps1','request.json')){
            $file=Join-Path $stage.FullName $name
            if([IO.File]::Exists($file)){
                Assert-NotReparsePoint $file
                Remove-Item -LiteralPath $file -Force -ErrorAction SilentlyContinue
            }
        }
        if(!@(Get-ChildItem -LiteralPath $stage.FullName -Force).Count){
            Remove-Item -LiteralPath $stage.FullName -Force -ErrorAction SilentlyContinue
        }
    }
    if(!@(Get-ChildItem -LiteralPath $root -Force).Count){
        Remove-Item -LiteralPath $root -Force -ErrorAction SilentlyContinue
    }
}
function Cancel-PendingSetup{
    if(![IO.Directory]::Exists($root)){return}
    Assert-NotReparsePoint $root
    $tasks=@(Get-ScheduledTask -TaskPath '\' | Where-Object {$_.TaskName -eq $taskName})
    if($tasks.Count){Unregister-ScheduledTask -TaskName $taskName -TaskPath '\' -Confirm:$false}
    Remove-Stages
}
try{
    if($Mode -eq 'Cancel'){Cancel-PendingSetup;exit 0}
    if($Mode -eq 'Resume'){
        Assert-NotReparsePoint $root
        if([IO.Path]::GetDirectoryName($PSScriptRoot) -ne $root -or
            [IO.Path]::GetFileName($PSScriptRoot) -notmatch '^[a-f0-9]{32}$'){
            throw 'Invalid deferred installation directory'
        }
        Assert-NotReparsePoint $PSScriptRoot
        $requestPath=Join-Path $PSScriptRoot 'request.json'
        $setup=Join-Path $PSScriptRoot 'setup.exe'
        Assert-NotReparsePoint $requestPath
        Assert-NotReparsePoint $setup
        $request=Get-Content -LiteralPath $requestPath -Raw | ConvertFrom-Json
        if($request.Language -notin @('1033','2052') -or $request.MountMenu -notin @('0','1') -or
            ![IO.Path]::IsPathRooted([string]$request.InstallDirectory)){
            throw 'Invalid deferred installation options'
        }
        # NSIS requires /D= to be last and the directory to be unquoted.
        $arguments="/S /RESUME=1 /LANG=$($request.Language) /MOUNTMENU=$($request.MountMenu) /D=$($request.InstallDirectory)"
        Write-ResumeLog "Resuming installation in $($request.InstallDirectory)"
        $process=Start-Process -FilePath $setup -ArgumentList $arguments -WorkingDirectory $programFiles -Wait -PassThru
        try{$result=$process.ExitCode}finally{$process.Dispose()}
        Write-ResumeLog "Resumed installer returned $result"
        if($result -eq 0){Cancel-PendingSetup}
        exit $result
    }
    if(!$SetupPath -or !$InstallDirectory){throw 'Setup path and installation directory are required'}
    Initialize-StageRoot
    $stage=Join-Path $root ([guid]::NewGuid().ToString('N'))
    $null=[IO.Directory]::CreateDirectory($stage)
    try{
        $stagedSetup=Join-Path $stage 'setup.exe'
        $stagedScript=Join-Path $stage 'resume.ps1'
        [IO.File]::Copy($SetupPath,$stagedSetup,$false)
        [IO.File]::Copy($PSCommandPath,$stagedScript,$false)
        @{
            InstallDirectory=[IO.Path]::GetFullPath($InstallDirectory)
            Language=$Language
            MountMenu=$MountMenu
        } | ConvertTo-Json -Compress | Set-Content -LiteralPath (Join-Path $stage 'request.json') -Encoding UTF8
        $identity=[Security.Principal.WindowsIdentity]::GetCurrent()
        try{
            $user=$identity.User.Value
            $principal=New-ScheduledTaskPrincipal -UserId $user -LogonType Interactive -RunLevel Highest
            $trigger=New-ScheduledTaskTrigger -AtLogOn -User $user
        }finally{$identity.Dispose()}
        $powershell=Join-Path ([Environment]::SystemDirectory) 'WindowsPowerShell\v1.0\powershell.exe'
        $arguments="-NoLogo -NoProfile -NonInteractive -WindowStyle Hidden -ExecutionPolicy Bypass -File ""$stagedScript"" -Mode Resume -Architecture $Architecture"
        $action=New-ScheduledTaskAction -Execute $powershell -Argument $arguments -WorkingDirectory $programFiles
        $settings=New-ScheduledTaskSettingsSet -MultipleInstances IgnoreNew -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -StartWhenAvailable
        Register-ScheduledTask -TaskName $taskName -TaskPath '\' -Action $action -Trigger $trigger -Principal $principal -Settings $settings -Description 'Complete the pending WinArchiveFSPro installation at administrator sign-in.' -Force | Out-Null
    }catch{
        Remove-Item -LiteralPath $stage -Recurse -Force -ErrorAction SilentlyContinue
        throw
    }
    Write-ResumeLog "Scheduled deferred installation: $taskName; installer: $stagedSetup"
    try{Remove-Stages $stage}catch{Write-ResumeLog "Previous setup cleanup: $($_.Exception.Message)"}
    exit 0
}catch{
    Write-ResumeLog $_.Exception.ToString()
    Write-Error $_ -ErrorAction Continue
    exit 1
}
