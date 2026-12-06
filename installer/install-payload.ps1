# SPDX-License-Identifier: GPL-3.0-only
param(
    [Parameter(Mandatory=$true)][string]$Source,
    [Parameter(Mandatory=$true)][string]$Destination,
    [string]$Uninstaller,
    [switch]$RestartExplorer
)
$ErrorActionPreference='Stop'
$log=Join-Path $env:TEMP 'WinArchiveFSPro-setup-files.log'
function Write-CopyLog([string]$message){
    try{Add-Content -LiteralPath $log -Value ("{0:o} {1}" -f [DateTime]::UtcNow,$message)}
    catch{Write-Warning $message}
}
function Get-PayloadHash([string]$path){
    $sharing=[IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete
    $stream=[IO.File]::Open($path,[IO.FileMode]::Open,[IO.FileAccess]::Read,$sharing)
    try{
        $sha=[Security.Cryptography.SHA256]::Create()
        try{return [BitConverter]::ToString($sha.ComputeHash($stream))}
        finally{$sha.Dispose()}
    }finally{$stream.Dispose()}
}
function Test-InUse([Exception]$exception,[string]$target){
    for($e=$exception;$e;$e=$e.InnerException){
        $code=$e.HResult -band 0xffff
        if($code -in @(32,33,1224)){return $true}
        # A mapped executable can also report access denied.
        if($code -eq 5 -and [IO.File]::Exists($target)){
            try{
                if(!([IO.File]::GetAttributes($target) -band [IO.FileAttributes]::ReadOnly)){return $true}
            }catch{}
        }
    }
    return $false
}
function Test-Writable([string]$target){
    $sharing=[IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete
    $check=[IO.File]::Open($target,[IO.FileMode]::Open,[IO.FileAccess]::Write,$sharing)
    $check.Dispose()
}
function Get-PayloadFiles([string]$directory,[string]$relativeDirectory){
    foreach($entry in Get-ChildItem -LiteralPath $directory -Force){
        $relative=if($relativeDirectory){Join-Path $relativeDirectory $entry.Name}else{$entry.Name}
        if($entry.PSIsContainer){Get-PayloadFiles $entry.FullName $relative}
        else{[pscustomobject]@{File=$entry;Relative=$relative}}
    }
}
function Invoke-PayloadUpdate{
    $script:blockedFiles=New-Object 'System.Collections.Generic.List[string]'
    $sourceRoot=(Resolve-Path -LiteralPath $Source).Path.TrimEnd('\')+'\'
    $targetRoot=[IO.Path]::GetFullPath($Destination).TrimEnd('\')+'\'
    Write-CopyLog "Updating application files in $targetRoot"
    foreach($name in @('archivefs.exe','WinArchiveFSPro.exe','WinArchiveFSPro.Unc.exe')){
        if(![IO.File]::Exists((Join-Path $sourceRoot $name))){throw "Application file is missing from the payload: $name"}
    }
    $unchanged=0
    $updates=New-Object 'System.Collections.Generic.List[object]'
    $blocked=$script:blockedFiles
    foreach($entry in Get-PayloadFiles $sourceRoot ''){
        $file=$entry.File
        $target=Join-Path $targetRoot $entry.Relative
        if([IO.Directory]::Exists($target)){throw "A directory occupies the destination file: $target"}
        if([IO.File]::Exists($target)){
            try{
                $existing=Get-Item -LiteralPath $target
                if($existing.Length -eq $file.Length -and
                    (Get-PayloadHash $target) -eq (Get-PayloadHash $file.FullName)){
                    $unchanged++
                    continue
                }
            }catch{
                if(!(Test-InUse $_.Exception $target)){throw}
                Write-CopyLog "Could not compare existing file $target : $($_.Exception.Message)"
            }
            try{Test-Writable $target}
            catch{
                if(!(Test-InUse $_.Exception $target)){throw}
                $blocked.Add($target)
                Write-CopyLog "File is in use: $target : $($_.Exception.Message)"
            }
        }
        $updates.Add(@{Source=$file.FullName;Target=$target})
    }
    if($Uninstaller -and [IO.File]::Exists($Uninstaller)){
        try{Test-Writable $Uninstaller}
        catch{
            if(!(Test-InUse $_.Exception $Uninstaller)){throw}
            $blocked.Add($Uninstaller)
            Write-CopyLog "Uninstaller is in use: $Uninstaller"
        }
    }
    # Check the entire payload before changing any installed application files.
    if($blocked.Count){
        Write-CopyLog "Cannot immediately replace $($blocked.Count) files"
        return 3010
    }
    foreach($update in $updates){
        $null=[IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($update.Target))
        for($attempt=0;$attempt -lt 3;$attempt++){
            try{[IO.File]::Copy($update.Source,$update.Target,$true);break}
            catch{
                if(!(Test-InUse $_.Exception $update.Target)){throw}
                if($attempt -eq 2){
                    Write-CopyLog "File became unavailable during the update: $($update.Target)"
                    $blocked.Add($update.Target)
                    return 3010
                }
                Start-Sleep -Milliseconds 250
            }
        }
    }
    Write-CopyLog "Updated $($updates.Count) files; retained $unchanged identical files"
    return 0
}
try{
    $result=Invoke-PayloadUpdate
    if($result -ne 3010){exit $result}
    $restart=$null
    try{
        . (Join-Path $PSScriptRoot 'restart-explorer.ps1')
        $current=[Diagnostics.Process]::GetCurrentProcess()
        try{$sessionId=[uint32]$current.SessionId}finally{$current.Dispose()}
        $restart=[ArchiveFSExplorerRestart]::ForFiles($script:blockedFiles.ToArray(),$sessionId)
    }catch{
        Write-CopyLog "Restart Manager detection: $($_.Exception.Message)"
    }
    if(!$restart){exit 3010}
    try{
        if(!$RestartExplorer){exit 3011}
        $shutdownResult=$restart.Shutdown()
        Write-CopyLog "Restart Manager Explorer shutdown returned $shutdownResult"
        if($shutdownResult -eq 0){$result=Invoke-PayloadUpdate}
    }finally{
        try{
            $restartResult=$restart.Restart()
            Write-CopyLog "Restart Manager Explorer restart returned $restartResult"
            if($restartResult -ne 0){Write-Warning 'Windows Explorer could not be restored by Restart Manager.'}
        }finally{$restart.Dispose()}
    }
    exit $result
}catch{
    Write-CopyLog $_.Exception.ToString()
    Write-Error $_ -ErrorAction Continue
    exit 1
}
