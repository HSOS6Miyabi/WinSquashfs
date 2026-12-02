# SPDX-License-Identifier: GPL-3.0-only
$ErrorActionPreference='Stop'
if($env:GITHUB_ACTIONS -ne 'true' -or $env:RUNNER_ENVIRONMENT -ne 'github-hosted'){return}

# Use the documented Windows OOBE policy on the disposable test machine.
# This changes whether the sign-in prompt is launched, not the privacy choices.
$policy='HKLM:\SOFTWARE\Policies\Microsoft\Windows\OOBE'
New-Item -Path $policy -Force|Out-Null
New-ItemProperty -Path $policy -Name DisablePrivacyExperience -Value 1 -PropertyType DWord -Force|Out-Null
if(!('ArchiveFSHostedDesktop' -as [type])){
    Add-Type @'
using System;
using System.Text;
using System.Runtime.InteropServices;
public static class ArchiveFSHostedDesktop {
    [DllImport("kernel32.dll",SetLastError=true)] private static extern IntPtr OpenProcess(uint access,bool inherit,uint pid);
    [DllImport("kernel32.dll")] private static extern bool CloseHandle(IntPtr process);
    [DllImport("kernel32.dll",CharSet=CharSet.Unicode)] private static extern int GetPackageFamilyName(IntPtr process,ref uint length,StringBuilder name);
    public static string PackageFamily(uint pid){
        IntPtr process=OpenProcess(0x1000,false,pid);
        if(process==IntPtr.Zero)return String.Empty;
        try{
            uint length=0;
            if(GetPackageFamilyName(process,ref length,null)!=122||length==0||length>4096)return String.Empty;
            var name=new StringBuilder((int)length);
            return GetPackageFamilyName(process,ref length,name)==0?name.ToString():String.Empty;
        }finally{CloseHandle(process);}
    }
}
'@
}
Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes
$session=(Get-Process -Id $PID).SessionId
$desktop=[System.Windows.Automation.AutomationElement]::RootElement
$heading=New-Object System.Windows.Automation.PropertyCondition(
    [System.Windows.Automation.AutomationElement]::NameProperty,'Choose privacy settings for your device')
foreach($process in @(Get-Process -Name WWAHost,CloudExperienceHost -ErrorAction SilentlyContinue)){
    if($process.SessionId -ne $session){continue}
    $family=[ArchiveFSHostedDesktop]::PackageFamily([uint32]$process.Id)
    $isPrivacyHost=$family -like 'Microsoft.Windows.CloudExperienceHost_*'
    if(!$isPrivacyHost){
        # WWAHost is also used by unrelated packaged applications. When it
        # does not expose a package identity, require the exact OOBE heading.
        $condition=New-Object System.Windows.Automation.PropertyCondition(
            [System.Windows.Automation.AutomationElement]::ProcessIdProperty,$process.Id)
        foreach($window in $desktop.FindAll([System.Windows.Automation.TreeScope]::Children,$condition)){
            if($window.Current.Name -eq 'Choose privacy settings for your device' -or
               $window.FindFirst([System.Windows.Automation.TreeScope]::Descendants,$heading)){
                $isPrivacyHost=$true;break
            }
        }
    }
    if(!$isPrivacyHost){continue}
    Write-Host "Closing the first-sign-in experience in hosted CI (PID $($process.Id))."
    if(!$process.HasExited){
        $process.CloseMainWindow()|Out-Null
        if(!$process.WaitForExit(3000)){
            $process.Kill()
            if(!$process.WaitForExit(5000)){throw 'First-sign-in experience did not close'}
        }
    }
}
