# SPDX-License-Identifier: GPL-3.0-only
param([Parameter(Mandatory=$true)][string]$InstallDirectory)
$ErrorActionPreference='Stop'
$log=Join-Path $env:TEMP 'WinArchiveFSPro-setup-stop.log'
function Write-StopLog([string]$message){
    try{Add-Content -LiteralPath $log -Value ("{0:o} {1}" -f [DateTime]::UtcNow,$message)}
    catch{Write-Warning $message}
}
try{
    Add-Type -TypeDefinition @'
using System;
using System.Text;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;
public static class ArchiveFSSetupProcess {
    public const uint Query = 0x1000, Terminate = 0x0001, Synchronize = 0x00100000;
    [DllImport("kernel32.dll", SetLastError=true)]
    public static extern SafeProcessHandle OpenProcess(uint access, bool inherit, uint pid);
    [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)]
    public static extern uint GetLongPathName(string path, StringBuilder buffer, uint size);
    [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)]
    static extern bool QueryFullProcessImageName(SafeProcessHandle process, uint flags, StringBuilder path, ref uint size);
    [DllImport("kernel32.dll", SetLastError=true)]
    public static extern uint WaitForSingleObject(SafeProcessHandle process, uint milliseconds);
    [DllImport("kernel32.dll", SetLastError=true)]
    static extern bool TerminateProcess(SafeProcessHandle process, uint exitCode);
    public static string ImagePath(SafeProcessHandle process) {
        var path = new StringBuilder(32768);
        uint size = (uint)path.Capacity;
        return QueryFullProcessImageName(process, 0, path, ref size) ? path.ToString() : null;
    }
    public static int Kill(SafeProcessHandle process) {
        return TerminateProcess(process, 1) ? 0 : Marshal.GetLastWin32Error();
    }
}
'@
    function Get-CanonicalPath([string]$path){
        $full=[IO.Path]::GetFullPath($path)
        $buffer=New-Object System.Text.StringBuilder 32768
        $length=[ArchiveFSSetupProcess]::GetLongPathName($full,$buffer,[uint32]$buffer.Capacity)
        if($length -gt 0 -and $length -lt $buffer.Capacity){return $buffer.ToString()}
        return $full
    }
    $root=(Get-CanonicalPath (Join-Path $InstallDirectory 'app')).TrimEnd('\')+'\'
    function Test-InstalledPath([string]$path){
        if(!$path){return $false}
        return (Get-CanonicalPath $path).StartsWith($root,[StringComparison]::OrdinalIgnoreCase)
    }
    function Get-InstalledProcesses{
        foreach($process in Get-Process){
            $handle=$null
            try{
                $handle=[ArchiveFSSetupProcess]::OpenProcess([ArchiveFSSetupProcess]::Query,$false,[uint32]$process.Id)
                if($handle.IsInvalid){continue}
                $path=[ArchiveFSSetupProcess]::ImagePath($handle)
                if(Test-InstalledPath $path){[pscustomobject]@{Id=$process.Id;Path=$path}}
            }catch{Write-StopLog "Could not inspect process $($process.Id): $($_.Exception.Message)"}
            finally{
                if($handle){$handle.Dispose()}
                $process.Dispose()
            }
        }
    }
    Write-StopLog "Installation directory: $InstallDirectory; resolved application directory: $root"
    $running=@(Get-InstalledProcesses)
    Write-StopLog "Found $($running.Count) installed processes"
    $agent=Join-Path $root 'WinArchiveFSPro.Unc.exe'
    if(($running|Where-Object {(Get-CanonicalPath $_.Path) -eq $agent}) -and (Test-Path -LiteralPath $agent)){
        $request=$null
        try{
            $request=Start-Process -FilePath $agent -ArgumentList '--stop' -WindowStyle Hidden -PassThru
            if(!$request.WaitForExit(8000)){
                $request.Kill()
                $null=$request.WaitForExit(3000)
            }
        }catch{Write-StopLog "UNC stop request: $($_.Exception.Message)"}
        finally{if($request){$request.Dispose()}}
    }
    $deadline=[DateTime]::UtcNow.AddSeconds(20)
    $access=[ArchiveFSSetupProcess]::Query -bor [ArchiveFSSetupProcess]::Terminate -bor [ArchiveFSSetupProcess]::Synchronize
    do{
        $running=@(Get-InstalledProcesses)
        if(!$running.Count){
            Start-Sleep -Milliseconds 250
            if(!@(Get-InstalledProcesses).Count){Write-StopLog 'All installed processes stopped';exit 0}
            continue
        }
        foreach($entry in $running){
            $handle=$null
            $process=$null
            try{
                # Verify the image through the same handle used to terminate it.
                $handle=[ArchiveFSSetupProcess]::OpenProcess($access,$false,[uint32]$entry.Id)
                if($handle.IsInvalid){Write-StopLog "Could not open process $($entry.Id) for termination";continue}
                $path=[ArchiveFSSetupProcess]::ImagePath($handle)
                if(!(Test-InstalledPath $path)){continue}
                if([ArchiveFSSetupProcess]::WaitForSingleObject($handle,0) -eq 0){continue}
                Write-StopLog "Stopping $($entry.Id): $path"
                try{
                    $process=Get-Process -Id $entry.Id -ErrorAction SilentlyContinue
                    if($process -and $process.MainWindowHandle -ne [IntPtr]::Zero){
                        $null=$process.CloseMainWindow()
                        if([ArchiveFSSetupProcess]::WaitForSingleObject($handle,1200) -eq 0){continue}
                    }
                }catch{Write-StopLog "Graceful close of $($entry.Id): $($_.Exception.Message)"}
                if([ArchiveFSSetupProcess]::WaitForSingleObject($handle,0) -ne 0){
                    Write-StopLog "Force terminating $($entry.Id): $path"
                    $code=[ArchiveFSSetupProcess]::Kill($handle)
                    if($code -ne 0 -and [ArchiveFSSetupProcess]::WaitForSingleObject($handle,0) -ne 0){
                        Write-StopLog "Termination of $($entry.Id) failed with Win32 error $code"
                        continue
                    }
                }
                if([ArchiveFSSetupProcess]::WaitForSingleObject($handle,3000) -ne 0){
                    Write-StopLog "Process $($entry.Id) did not stop"
                }
            }catch{Write-StopLog "Stopping process $($entry.Id): $($_.Exception.Message)"}
            finally{
                if($process){$process.Dispose()}
                if($handle){$handle.Dispose()}
            }
        }
        Start-Sleep -Milliseconds 250
    }while([DateTime]::UtcNow -lt $deadline)
    $remaining=@(Get-InstalledProcesses)
    if($remaining.Count){
        foreach($entry in $remaining){Write-StopLog "Still active: $($entry.Id): $($entry.Path)"}
        exit 1
    }
    Write-StopLog 'All installed processes stopped'
    exit 0
}catch{
    Write-StopLog $_.Exception.ToString()
    Write-Error $_ -ErrorAction Continue
    exit 1
}
