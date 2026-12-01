# SPDX-License-Identifier: GPL-3.0-only
param([Parameter(Mandatory=$true)][string]$Image)
$ErrorActionPreference='Stop'
& (Join-Path $PSScriptRoot 'prepare-ci-desktop.ps1')
$Image=(Resolve-Path -LiteralPath $Image).Path
$folder=Split-Path -Parent $Image
$leaf=Split-Path -Leaf $Image
$stem=[IO.Path]::GetFileNameWithoutExtension($leaf)
Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes,System.Drawing,System.Windows.Forms
if(!('ArchiveFSExplorerInput' -as [type])){
    Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class ArchiveFSExplorerInput {
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr window);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [StructLayout(LayoutKind.Sequential)] public struct Point {public int X,Y;}
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr window,IntPtr after,int x,int y,int width,int height,uint flags);
    [DllImport("user32.dll")] public static extern IntPtr WindowFromPoint(Point point);
    [DllImport("user32.dll")] public static extern IntPtr GetAncestor(IntPtr window,uint flags);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr window,out uint process);
    [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr window,System.Text.StringBuilder text,int count);
    public static IntPtr RootAt(int x,int y) {
        return GetAncestor(WindowFromPoint(new Point{X=x,Y=y}),2);
    }
    public static string Describe(IntPtr window) {
        uint process;
        GetWindowThreadProcessId(window,out process);
        var title=new System.Text.StringBuilder(256);
        GetWindowText(window,title,title.Capacity);
        string name="unknown";
        try {name=System.Diagnostics.Process.GetProcessById((int)process).ProcessName;} catch {}
        return name+" ("+process+"): "+title;
    }
    [DllImport("user32.dll")] public static extern bool ShowWindowAsync(IntPtr window,int command);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x,int y);
    [DllImport("user32.dll")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr value);
    [DllImport("user32.dll")] public static extern void mouse_event(uint flags,uint dx,uint dy,uint data,UIntPtr info);
    public static void RightClick(int x,int y) {
        if(!SetCursorPos(x,y)) throw new InvalidOperationException("Could not position cursor");
        mouse_event(0x0008,0,0,0,UIntPtr.Zero);
        mouse_event(0x0010,0,0,0,UIntPtr.Zero);
    }
    public static void LeftClick(int x,int y) {
        if(!SetCursorPos(x,y)) throw new InvalidOperationException("Could not position cursor");
        mouse_event(0x0002,0,0,0,UIntPtr.Zero);
        mouse_event(0x0004,0,0,0,UIntPtr.Zero);
    }
}
'@
}
$previousDpi=[ArchiveFSExplorerInput]::SetThreadDpiAwarenessContext([IntPtr](-4))
$root=[System.Windows.Automation.AutomationElement]::RootElement
$scope=[System.Windows.Automation.TreeScope]::Descendants
$nameProperty=[System.Windows.Automation.AutomationElement]::NameProperty
$processProperty=[System.Windows.Automation.AutomationElement]::ProcessIdProperty
$shell=New-Object -ComObject Shell.Application
$existing=@($shell.Windows()|ForEach-Object {[Int64]$_.HWND})
$window=$null
$screenshotDir=Join-Path (Split-Path -Parent $PSScriptRoot) 'artifacts\screenshots'
New-Item -ItemType Directory -Force $screenshotDir|Out-Null
function Save-MenuScreenshot([string]$name){
    $screen=[Windows.Forms.SystemInformation]::VirtualScreen
    $bitmap=New-Object Drawing.Bitmap $screen.Width,$screen.Height
    $graphics=[Drawing.Graphics]::FromImage($bitmap)
    try{
        $graphics.CopyFromScreen($screen.Left,$screen.Top,0,0,$screen.Size)
        $bitmap.Save((Join-Path $screenshotDir $name),[Drawing.Imaging.ImageFormat]::Png)
    }finally{$graphics.Dispose();$bitmap.Dispose()}
}
function Wait-Explorer([scriptblock]$check,[string]$description,[int]$seconds=40){
    $deadline=[DateTime]::UtcNow.AddSeconds($seconds)
    $lastError=''
    do{
        try{$r=& $check;if($r){return $r}}catch{$lastError=$_.Exception.Message}
        Start-Sleep -Milliseconds 200
    }while([DateTime]::UtcNow -lt $deadline)
    throw "Timeout: $description. $lastError"
}
function Find-FileElement($element){
    $full=New-Object System.Windows.Automation.PropertyCondition($nameProperty,$leaf)
    $short=New-Object System.Windows.Automation.PropertyCondition($nameProperty,$stem)
    $condition=New-Object System.Windows.Automation.OrCondition($full,$short)
    foreach($candidate in $element.FindAll($scope,$condition)){
        $type=$candidate.Current.ControlType
        if(!$candidate.Current.IsOffscreen -and
            ($type -eq [System.Windows.Automation.ControlType]::ListItem -or
             $type -eq [System.Windows.Automation.ControlType]::DataItem)){
            return $candidate
        }
    }
}
function Find-MenuElement([string]$name){
    $condition=New-Object System.Windows.Automation.PropertyCondition($nameProperty,$name)
    foreach($candidate in $root.FindAll($scope,$condition)){
        if(!$candidate.Current.IsOffscreen){
            $type=$candidate.Current.ControlType
            if($type -eq [System.Windows.Automation.ControlType]::MenuItem -or
                $type -eq [System.Windows.Automation.ControlType]::Button){return $candidate}
        }
    }
}
try{
    # Open the real Explorer window, select the archive and invoke its context menu.
    $shell.Open($folder)
    $window=Wait-Explorer {
        foreach($w in $shell.Windows()){
            try{
                if($w.Document.Folder.Self.Path.TrimEnd('\') -eq $folder.TrimEnd('\')){return $w}
            }catch{}
        }
    } 'Explorer folder'
    $hwnd=[IntPtr]([Int64]$window.HWND)
    [ArchiveFSExplorerInput]::ShowWindowAsync($hwnd,9)|Out-Null
    [ArchiveFSExplorerInput]::SetWindowPos($hwnd,[IntPtr](-1),0,0,0,0,0x0043)|Out-Null
    [ArchiveFSExplorerInput]::SetForegroundWindow($hwnd)|Out-Null
    $null=Wait-Explorer {
        if([ArchiveFSExplorerInput]::GetForegroundWindow() -eq $hwnd){return $true}
        [ArchiveFSExplorerInput]::SetForegroundWindow($hwnd)|Out-Null
    } 'Explorer foreground window' 10
    $shellItem=$window.Document.Folder.ParseName($leaf)
    if(!$shellItem){throw 'Explorer did not resolve the archive file'}
    $window.Document.SelectItem($shellItem,0x1d)
    $automation=[System.Windows.Automation.AutomationElement]::FromHandle($hwnd)
    $item=Wait-Explorer {Find-FileElement $automation} 'archive item in Explorer'
    $point=$item.GetClickablePoint()
    $null=Wait-Explorer {
        $visible=[ArchiveFSExplorerInput]::RootAt([int]$point.X,[int]$point.Y)
        if($visible -eq $hwnd){return $true}
        # The onboarding window can appear after the desktop preparation step.
        if($env:GITHUB_ACTIONS -eq 'true' -and $env:RUNNER_ENVIRONMENT -eq 'github-hosted'){
            $description=[ArchiveFSExplorerInput]::Describe($visible)
            if($description -match '^WWAHost \((\d+)\): Microsoft account        [ArchiveFSExplorerInput]::SetWindowPos($hwnd,[IntPtr](-1),0,0,0,0,0x0043)|Out-Null
        throw "File selection is covered by $([ArchiveFSExplorerInput]::Describe($visible))"
    } 'Explorer file is visible at its clickable point' 10
    [ArchiveFSExplorerInput]::RightClick([int]$point.X,[int]$point.Y)
    $null=Wait-Explorer {
        $more=Find-MenuElement 'Show more options'
        if(!$more){$more=Find-MenuElement '显示更多选项'}
        $more
    } 'Windows 11 modern context menu'
    $mount=Wait-Explorer {Find-MenuElement 'Mount (WinArchiveFSPro)'} 'first-level WinArchiveFSPro Mount command'
    Save-MenuScreenshot 'win11-modern-mount-menu.png'
    $invoke=$null
    if($mount.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern,[ref]$invoke)){
        $invoke.Invoke()
    }else{
        $point=$mount.GetClickablePoint()
        [ArchiveFSExplorerInput]::LeftClick([int]$point.X,[int]$point.Y)
    }
    Write-Host 'PASS Windows 11 first-level Explorer Mount menu is visible and invoked'
}catch{
    try{Save-MenuScreenshot 'win11-modern-mount-menu-failure.png'}catch{}
    throw
}finally{
    if($window){
        try{[ArchiveFSExplorerInput]::SetWindowPos([IntPtr]([Int64]$window.HWND),[IntPtr](-2),0,0,0,0,0x0013)|Out-Null}catch{}
        if([Int64]$window.HWND -notin $existing){try{$window.Quit()}catch{}}
    }
    if($previousDpi -ne [IntPtr]::Zero){[ArchiveFSExplorerInput]::SetThreadDpiAwarenessContext($previousDpi)|Out-Null}
}
){
                $overlay=Get-Process -Id ([int]$Matches[1]) -ErrorAction SilentlyContinue
                if($overlay -and $overlay.ProcessName -eq 'WWAHost' -and $overlay.SessionId -eq (Get-Process -Id $PID).SessionId){
                    Write-Host "Closing onboarding window: $description"
                    Stop-Process -Id $overlay.Id -Force -ErrorAction SilentlyContinue
                }
            }
        }
        [ArchiveFSExplorerInput]::SetWindowPos($hwnd,[IntPtr](-1),0,0,0,0,0x0043)|Out-Null
        throw "File selection is covered by $([ArchiveFSExplorerInput]::Describe($visible))"
    } 'Explorer file is visible at its clickable point' 10
    [ArchiveFSExplorerInput]::RightClick([int]$point.X,[int]$point.Y)
    $null=Wait-Explorer {
        $more=Find-MenuElement 'Show more options'
        if(!$more){$more=Find-MenuElement '显示更多选项'}
        $more
    } 'Windows 11 modern context menu'
    $mount=Wait-Explorer {Find-MenuElement 'Mount (WinArchiveFSPro)'} 'first-level WinArchiveFSPro Mount command'
    Save-MenuScreenshot 'win11-modern-mount-menu.png'
    $invoke=$null
    if($mount.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern,[ref]$invoke)){
        $invoke.Invoke()
    }else{
        $point=$mount.GetClickablePoint()
        [ArchiveFSExplorerInput]::LeftClick([int]$point.X,[int]$point.Y)
    }
    Write-Host 'PASS Windows 11 first-level Explorer Mount menu is visible and invoked'
}catch{
    try{Save-MenuScreenshot 'win11-modern-mount-menu-failure.png'}catch{}
    throw
}finally{
    if($window){
        try{[ArchiveFSExplorerInput]::SetWindowPos([IntPtr]([Int64]$window.HWND),[IntPtr](-2),0,0,0,0,0x0013)|Out-Null}catch{}
        if([Int64]$window.HWND -notin $existing){try{$window.Quit()}catch{}}
    }
    if($previousDpi -ne [IntPtr]::Zero){[ArchiveFSExplorerInput]::SetThreadDpiAwarenessContext($previousDpi)|Out-Null}
}
