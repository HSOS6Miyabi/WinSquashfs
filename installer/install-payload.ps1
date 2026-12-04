# SPDX-License-Identifier: GPL-3.0-only
param(
    [Parameter(Mandatory=$true)][string]$Source,
    [Parameter(Mandatory=$true)][string]$Destination
)
$ErrorActionPreference='Stop'
$sourceRoot=(Resolve-Path -LiteralPath $Source).Path.TrimEnd('\')+'\'
$targetRoot=[IO.Path]::GetFullPath($Destination).TrimEnd('\')+'\'
$log=Join-Path $env:TEMP 'WinArchiveFSPro-setup-files.log'
function Write-CopyLog([string]$message){
    Add-Content -LiteralPath $log -Value ("{0:o} {1}" -f [DateTime]::UtcNow,$message)
}
function Get-PayloadHash([string]$path){
    $stream=[IO.File]::Open($path,[IO.FileMode]::Open,[IO.FileAccess]::Read,[IO.FileShare]::Read)
    try{
        $sha=[Security.Cryptography.SHA256]::Create()
        try{return [BitConverter]::ToString($sha.ComputeHash($stream))}
        finally{$sha.Dispose()}
    }finally{$stream.Dispose()}
}
try{
    Write-CopyLog "Updating application files in $targetRoot"
    $unchanged=0
    $updates=New-Object 'System.Collections.Generic.List[object]'
    function Get-PayloadFiles([string]$directory,[string]$relativeDirectory){
        foreach($entry in Get-ChildItem -LiteralPath $directory -Force){
            $relative=if($relativeDirectory){Join-Path $relativeDirectory $entry.Name}else{$entry.Name}
            if($entry.PSIsContainer){
                Get-PayloadFiles $entry.FullName $relative
            }else{
                [pscustomobject]@{File=$entry;Relative=$relative}
            }
        }
    }
    foreach($entry in Get-PayloadFiles $sourceRoot ''){
        $file=$entry.File
        $target=Join-Path $targetRoot $entry.Relative
        if([IO.File]::Exists($target)){
            $existing=Get-Item -LiteralPath $target
            if($existing.Length -eq $file.Length -and
                (Get-PayloadHash $target) -eq (Get-PayloadHash $file.FullName)){
                $unchanged++
                continue
            }
            # Check changed existing files before replacing any of them.
            try{
                $check=[IO.File]::Open($target,[IO.FileMode]::Open,[IO.FileAccess]::Write,[IO.FileShare]::Read)
                $check.Dispose()
            }catch{
                throw "Cannot replace $target : $($_.Exception.Message)"
            }
        }
        $updates.Add(@{Source=$file.FullName;Target=$target})
    }
    foreach($update in $updates){
        $null=[IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($update.Target))
        try{[IO.File]::Copy($update.Source,$update.Target,$true)}
        catch{throw "Cannot update $($update.Target) : $($_.Exception.Message)"}
    }
    foreach($name in @('archivefs.exe','WinArchiveFSPro.exe','WinArchiveFSPro.Unc.exe')){
        if(![IO.File]::Exists((Join-Path $targetRoot $name))){throw "Application file is missing: $name"}
    }
    Write-CopyLog "Updated $($updates.Count) files; retained $unchanged identical files"
    exit 0
}catch{
    Write-CopyLog $_.Exception.ToString()
    Write-Error $_ -ErrorAction Continue
    exit 1
}
