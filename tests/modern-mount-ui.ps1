# SPDX-License-Identifier: GPL-3.0-only
param(
    [Parameter(Mandatory=$true)][string]$Image,
    [Parameter(Mandatory=$true)][scriptblock]$VerifyInvocation
)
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
    [StructLayout(LayoutKind.Sequential)] public struct MouseInput {
        public int X,Y;
        public uint Data,Flags,Time;
        public UIntPtr Extra;
    }
    [StructLayout(LayoutKind.Sequential)] public struct KeyboardInput {
        public ushort Key,Scan;
        public uint Flags,Time;
        public UIntPtr Extra;
    }
    [StructLayout(LayoutKind.Explicit)] public struct InputUnion {
        [FieldOffset(0)] public MouseInput Mouse;
        [FieldOffset(0)] public KeyboardInput Keyboard;
    }
    [StructLayout(LayoutKind.Sequential)] public struct Input {
        public uint Type;
        public InputUnion Value;
    }
    [DllImport("user32.dll",SetLastError=true)]
    static extern uint SendInput(uint count,Input[] inputs,int size);
    static void Send(Input input) {
        if(SendInput(1,new[]{input},Marshal.SizeOf(typeof(Input)))!=1)
            throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error(),"SendInput failed");
    }
    static void Mouse(uint flags) {
        Send(new Input{Type=0,Value=new InputUnion{Mouse=new MouseInput{Flags=flags}}});
    }
    static void Key(ushort key,uint flags) {
        Send(new Input{Type=1,Value=new InputUnion{Keyboard=new KeyboardInput{Key=key,Flags=flags}}});
    }
    static void Click(int x,int y,uint down,uint up) {
        if(!SetCursorPos(x,y)) throw new InvalidOperationException("Could not position cursor");
        System.Threading.Thread.Sleep(100);
        Mouse(down);
        System.Threading.Thread.Sleep(100);
        Mouse(up);
    }
    public static void RightClick(int x,int y) { Click(x,y,0x0008,0x0010); }
    public static void LeftClick(int x,int y) { Click(x,y,0x0002,0x0004); }
    public static void MenuKey() {
        Key(0x5D,1);
        System.Threading.Thread.Sleep(100);
        Key(0x5D,3);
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
    # Locate the actual folder view before interacting with its file list.
    $explorer=Join-Path $env:WINDIR 'explorer.exe'
    $launches=@(
        @{Name='Shell.Open'; Timeout=15; Launch={ $shell.Open($folder) }}
        @{Name='Explorer /select'; Timeout=25; Launch={
            Start-Process -FilePath $explorer -ArgumentList ('/select,"{0}"' -f $Image)
        }}
        @{Name='Explorer /n'; Timeout=30; Launch={
            Start-Process -FilePath $explorer -ArgumentList ('/n,"{0}"' -f $folder)
        }}
    )
    $launchErrors=@()
    foreach($launch in $launches){
        try{
            # Shell registration can change while Windows finishes installing
            # a package or preparing the interactive desktop.
            $shell=New-Object -ComObject Shell.Application
            Write-Host "Opening Explorer folder via $($launch.Name)"
            & $launch.Launch
            $window=Wait-Explorer {
                foreach($w in $shell.Windows()){
                    try{
                        if([Int64]$w.HWND -ne 0 -and
                           $w.Document.Folder.Self.Path.TrimEnd('\') -eq $folder.TrimEnd('\') -and
                           $w.Document.Folder.ParseName($leaf)){return $w}
                    }catch{}
                }
            } "Explorer folder ($($launch.Name))" $launch.Timeout
            break
        }catch{
            $launchErrors+= "$($launch.Name): $($_.Exception.Message)"
            Write-Host $launchErrors[-1]
            try{
                foreach($w in $shell.Windows()){
                    try{Write-Host "Explorer window $($w.HWND): $($w.LocationURL)"}catch{}
                }
            }catch{Write-Host "Shell window enumeration: $($_.Exception.Message)"}
        }
    }
    if(!$window){
        throw "Could not open the archive folder in Explorer. $($launchErrors -join '; ')"
    }
    $hwnd=[IntPtr]([Int64]$window.HWND)
    [ArchiveFSExplorerInput]::ShowWindowAsync($hwnd,9)|Out-Null
    [ArchiveFSExplorerInput]::SetWindowPos($hwnd,[IntPtr](-1),0,0,0,0,0x0043)|Out-Null
    [ArchiveFSExplorerInput]::SetForegroundWindow($hwnd)|Out-Null
    $shellItem=$window.Document.Folder.ParseName($leaf)
    if(!$shellItem){throw 'Explorer did not resolve the archive file'}
    $window.Document.SelectItem($shellItem,0x1d)
    $automation=[System.Windows.Automation.AutomationElement]::FromHandle($hwnd)
    $item=Wait-Explorer {Find-FileElement $automation} 'archive item in Explorer'
    $modernMenu={
        $more=Find-MenuElement 'Show more options'
        if(!$more){$more=Find-MenuElement '显示更多选项'}
        $more
    }
    function Dismiss-TestOverlay([IntPtr]$handle){
        if($env:GITHUB_ACTIONS -ne 'true' -or $env:RUNNER_ENVIRONMENT -ne 'github-hosted'){return}
        $description=[ArchiveFSExplorerInput]::Describe($handle)
        if($description -match '^StartMenuExperienceHost \((\d+)\): Start$' -or
           $description -match '^WWAHost \((\d+)\): Microsoft account$'){
            $overlay=Get-Process -Id ([int]$Matches[1]) -ErrorAction SilentlyContinue
            if($overlay -and $overlay.ProcessName -in @('WWAHost','StartMenuExperienceHost') -and
               $overlay.SessionId -eq (Get-Process -Id $PID).SessionId){
                Write-Host "Closing test desktop overlay: $description"
                Stop-Process -Id $overlay.Id -Force -ErrorAction SilentlyContinue
                Start-Sleep -Milliseconds 1200
            }
        }
    }
    function Visible-FilePoint {
        $item=Find-FileElement $automation
        if(!$item){return}
        $rect=$item.Current.BoundingRectangle
        $y=[int]($rect.Top+$rect.Height/2)
        foreach($fraction in @(0.95,0.08,0.5,0.75,0.25)){
            $x=[int]($rect.Left+$rect.Width*$fraction)
            $visible=[ArchiveFSExplorerInput]::RootAt($x,$y)
            if($visible -eq $hwnd){return [System.Windows.Point]::new($x,$y)}
            Dismiss-TestOverlay $visible
        }
    }
    function Reset-MountMenu {
        Dismiss-TestOverlay ([ArchiveFSExplorerInput]::GetForegroundWindow())
        $foreground=[ArchiveFSExplorerInput]::GetForegroundWindow()
        if([ArchiveFSExplorerInput]::Describe($foreground) -match '^explorer \('){
            [System.Windows.Forms.SendKeys]::SendWait('{ESC}')
        }
        Start-Sleep -Milliseconds 300
    }
    function Open-MountMenu([int]$invocation) {
        [ArchiveFSExplorerInput]::ShowWindowAsync($hwnd,3)|Out-Null
        $lastError=''
        for($attempt=0;$attempt -lt 6;$attempt++){
            try{
                Reset-MountMenu
                [ArchiveFSExplorerInput]::SetWindowPos($hwnd,[IntPtr](-1),0,0,0,0,0x0043)|Out-Null
                [ArchiveFSExplorerInput]::SetForegroundWindow($hwnd)|Out-Null
                $window.Document.SelectItem($shellItem,0x1d)
                $item=Wait-Explorer {Find-FileElement $automation} 'selected archive item' 15
                try{$item.SetFocus()}catch{Write-Host "Explorer item focus: $($_.Exception.Message)"}
                $filePoint=Wait-Explorer {Visible-FilePoint} 'uncovered file row' 15
                if([ArchiveFSExplorerInput]::GetForegroundWindow() -ne $hwnd){
                    [ArchiveFSExplorerInput]::LeftClick([int]$filePoint.X,[int]$filePoint.Y)
                }
                Start-Sleep -Milliseconds 800
                $filePoint=Wait-Explorer {Visible-FilePoint} 'stable Explorer file row' 15
                if($attempt -lt 4){
                    [ArchiveFSExplorerInput]::RightClick([int]$filePoint.X,[int]$filePoint.Y)
                }else{
                    if([ArchiveFSExplorerInput]::GetForegroundWindow() -ne $hwnd){
                        throw 'Explorer did not retain keyboard focus'
                    }
                    [ArchiveFSExplorerInput]::MenuKey()
                }
                $null=Wait-Explorer $modernMenu 'Windows 11 modern context menu' 8
                $null=Wait-Explorer {Find-MenuElement 'Mount (WinArchiveFSPro)'} 'first-level WinArchiveFSPro Mount command' 8
                # Closing an overlay can also dismiss the popup. Retry the
                # entire selection and menu interaction whenever that happens.
                $point=Wait-Explorer {
                    $more=& $modernMenu
                    $command=Find-MenuElement 'Mount (WinArchiveFSPro)'
                    if(!$more -or !$command -or !$command.Current.IsEnabled){return}
                    $bounds=$command.Current.BoundingRectangle
                    if($bounds.Width -le 0 -or $bounds.Height -le 0){return}
                    $commandPoint=[System.Windows.Point]::new(
                        $bounds.Left+$bounds.Width/2,$bounds.Top+$bounds.Height/2)
                    $target=[ArchiveFSExplorerInput]::RootAt([int]$commandPoint.X,[int]$commandPoint.Y)
                    $description=[ArchiveFSExplorerInput]::Describe($target)
                    if($description -notmatch '^explorer \('){
                        Write-Host "Mount menu obscured by: $description"
                        Dismiss-TestOverlay $target
                        return
                    }
                    if(!(& $modernMenu)){return}
                    $commandPoint
                } 'unobstructed Mount menu command' 8
                Save-MenuScreenshot 'win11-modern-mount-menu.png'
                return $point
            }catch{
                $lastError=$_.Exception.Message
                Write-Host "Explorer menu attempt ${attempt}: $lastError; foreground: $([ArchiveFSExplorerInput]::Describe([ArchiveFSExplorerInput]::GetForegroundWindow()))"
                Save-MenuScreenshot ("win11-context-"+$invocation+"-"+$attempt+".png")
            }
        }
        throw "Windows 11 Mount menu could not be opened and reached by native input: $lastError"
    }
    $applicationBefore=@(Get-Process WinArchiveFSPro -ErrorAction SilentlyContinue|ForEach-Object Id)
    $launched=$false
    $invocationError=''
    for($invokeAttempt=0;$invokeAttempt -lt 3 -and !$launched;$invokeAttempt++){
        try{
            $point=Open-MountMenu $invokeAttempt
            # Confirm the popup is still visible immediately before clicking.
            if(!(& $modernMenu) -or
               [ArchiveFSExplorerInput]::Describe([ArchiveFSExplorerInput]::RootAt([int]$point.X,[int]$point.Y)) -notmatch '^explorer \('){
                throw 'The modern context menu was dismissed before invocation'
            }
            [ArchiveFSExplorerInput]::LeftClick([int]$point.X,[int]$point.Y)
            $null=Wait-Explorer {
                foreach($process in @(Get-Process WinArchiveFSPro -ErrorAction SilentlyContinue)){
                    if($process.Id -notin $applicationBefore){return $process.Id}
                }
            } 'WinArchiveFSPro process after Explorer Mount command' 10
            $launched=$true
        }catch{
            $invocationError=$_.Exception.Message
            Save-MenuScreenshot ("win11-mount-invocation-attempt-"+$invokeAttempt+".png")
            Write-Host "Explorer Mount invocation attempt ${invokeAttempt}: $invocationError"
            Reset-MountMenu
        }
    }
    if(!$launched){throw "Windows 11 Mount command did not launch WinArchiveFSPro: $invocationError"}
    # Keep the Explorer window alive until the asynchronously launched
    # command has completed its observable work.
    & $VerifyInvocation
    Write-Host 'PASS Windows 11 first-level Explorer Mount menu invocation'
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
