# SPDX-License-Identifier: GPL-3.0-only
param([Parameter(Mandatory=$true)][string]$InstallDirectory)
$ErrorActionPreference='Stop'
Add-Type -TypeDefinition @'
using System;
using System.Text;
using System.Runtime.InteropServices;
public static class ArchiveFSSetupPath {
    [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)]
    public static extern uint GetLongPathName(string path, StringBuilder buffer, uint size);
}
'@
function Get-CanonicalPath([string]$path){
    $full=[IO.Path]::GetFullPath($path)
    $buffer=New-Object System.Text.StringBuilder 32768
    $length=[ArchiveFSSetupPath]::GetLongPathName($full,$buffer,[uint32]$buffer.Capacity)
    if($length -gt 0 -and $length -lt $buffer.Capacity){return $buffer.ToString()}
    return $full
}
$root=(Get-CanonicalPath (Join-Path $InstallDirectory 'app')).TrimEnd('\')+'\'
function Test-InstalledPath([string]$path){
    if(!$path){return $false}
    return (Get-CanonicalPath $path).StartsWith($root,[StringComparison]::OrdinalIgnoreCase)
}
$log=Join-Path $env:TEMP 'WinArchiveFSPro-setup-stop.log'
function Write-StopLog([string]$message){
    Add-Content -LiteralPath $log -Value ("{0:o} {1}" -f [DateTime]::UtcNow,$message)
}
function Get-InstalledProcesses {
    @(Get-CimInstance Win32_Process | Where-Object {
        Test-InstalledPath $_.ExecutablePath
    })
}
try {
    Write-StopLog "Installation directory: $InstallDirectory; resolved application directory: $root"
    $running=@(Get-InstalledProcesses)
    Write-StopLog "Found $($running.Count) installed processes"
    $agent=Join-Path $root 'WinArchiveFSPro.Unc.exe'
    if(($running|Where-Object {(Get-CanonicalPath $_.ExecutablePath) -eq $agent}) -and (Test-Path -LiteralPath $agent)){
        $request=Start-Process -FilePath $agent -ArgumentList '--stop' -WindowStyle Hidden -PassThru
        try {
            if(!$request.WaitForExit(8000)){
                $request.Kill()
                $null=$request.WaitForExit(3000)
            }
        } finally {$request.Dispose()}
    }
    $deadline=[DateTime]::UtcNow.AddSeconds(20)
    do {
        $running=@(Get-InstalledProcesses)
        if(!$running.Count){
            Start-Sleep -Milliseconds 250
            if(!@(Get-InstalledProcesses).Count){Write-StopLog 'All installed processes stopped';exit 0}
            continue
        }
        foreach($entry in $running){
            $process=Get-Process -Id $entry.ProcessId -ErrorAction SilentlyContinue
            if(!$process){continue}
            try {
                if($process.HasExited){continue}
                # Retain a handle to this exact process and confirm its executable path.
                $null=$process.Handle
                if(!(Test-InstalledPath $process.Path)){continue}
                Write-StopLog "Stopping $($process.Id): $($process.Path)"
                if($process.MainWindowHandle -ne [IntPtr]::Zero){
                    $null=$process.CloseMainWindow()
                    if($process.WaitForExit(1200)){continue}
                }
                if(!$process.HasExited){
                    Write-StopLog "Force terminating $($process.Id): $($process.Path)"
                    $process.Kill()
                }
                if(!$process.WaitForExit(3000)){throw "Process $($entry.ProcessId) did not stop"}
            } catch {
                if(!$process.HasExited){throw}
            } finally {$process.Dispose()}
        }
    } while([DateTime]::UtcNow -lt $deadline)
    if(@(Get-InstalledProcesses).Count){throw 'Installed processes remain active'}
    exit 0
} catch {
    Write-StopLog $_.Exception.ToString()
    Write-Error $_ -ErrorAction Continue
    exit 1
}
