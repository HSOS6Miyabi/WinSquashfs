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
try{
    Write-CopyLog "Updating application files in $targetRoot"
    $unchanged=0
    $updates=New-Object 'System.Collections.Generic.List[object]'
    foreach($file in Get-ChildItem -LiteralPath $sourceRoot -Recurse -File){
        $relative=$file.FullName.Substring($sourceRoot.Length)
        $target=Join-Path $targetRoot $relative
        if([IO.File]::Exists($target)){
            $existing=Get-Item -LiteralPath $target
            if($existing.Length -eq $file.Length -and
                (Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash -eq (Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash){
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
    Write-CopyLog "Updated $($updates.Count) files; retained $unchanged identical files"
    exit 0
}catch{
    Write-CopyLog $_.Exception.ToString()
    Write-Error $_ -ErrorAction Continue
    exit 1
}
