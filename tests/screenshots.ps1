# Capture the real interactive WinUI window on Windows CI.
& (Join-Path $PSScriptRoot '../scripts/prepare-ci-desktop.ps1')
Add-Type -AssemblyName System.Drawing,System.Windows.Forms
if(!('WindowCapture' -as [type])){
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class WindowCapture {
    [StructLayout(LayoutKind.Sequential)]
    public struct Rect { public int Left, Top, Right, Bottom; }
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out Rect r);
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int w, int height, uint flags);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] private static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] private static extern bool BringWindowToTop(IntPtr h);
    [DllImport("user32.dll")] private static extern bool AttachThreadInput(uint source,uint destination,bool attach);
    [DllImport("user32.dll")] private static extern bool IsIconic(IntPtr h);
    [DllImport("user32.dll")] private static extern bool ShowWindowAsync(IntPtr h,int command);
    [DllImport("kernel32.dll")] private static extern uint GetCurrentThreadId();
    public static bool Activate(IntPtr h){
        if(IsIconic(h))ShowWindowAsync(h,9);
        uint pid;
        uint targetThread=GetWindowThreadProcessId(h,out pid);
        if(targetThread==0)return false;
        if(SetForegroundWindow(h)||ForegroundProcessId()==pid)return true;
        uint current=GetCurrentThreadId(),foregroundPid;
        uint foreground=GetWindowThreadProcessId(GetForegroundWindow(),out foregroundPid);
        bool attached=false;
        try{
            if(foreground!=0&&foreground!=current)attached=AttachThreadInput(current,foreground,true);
            BringWindowToTop(h);
            SetForegroundWindow(h);
        }finally{
            if(attached)AttachThreadInput(current,foreground,false);
        }
        return ForegroundProcessId()==pid;
    }
    [DllImport("user32.dll")] private static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    [DllImport("user32.dll")] private static extern bool SetCursorPos(int x,int y);
    [DllImport("user32.dll")] private static extern void mouse_event(uint flags,uint dx,uint dy,uint data,UIntPtr info);
    public static uint ForegroundProcessId(){uint pid;GetWindowThreadProcessId(GetForegroundWindow(),out pid);return pid;}
    [StructLayout(LayoutKind.Sequential)]
    public struct Point { public int X, Y; }
    [DllImport("user32.dll")] private static extern IntPtr WindowFromPoint(Point point);
    public static bool IsWindowUnobscured(IntPtr h,uint expectedPid){
        Rect r;
        if(!GetWindowRect(h,out r))return false;
        foreach(int x in new[]{25,50,75}){
            foreach(int y in new[]{15,50,85}){
                var p=new Point{X=r.Left+(r.Right-r.Left)*x/100,Y=r.Top+(r.Bottom-r.Top)*y/100};
                uint pid;
                var w=WindowFromPoint(p);
                if(w==IntPtr.Zero||GetWindowThreadProcessId(w,out pid)==0||pid!=expectedPid)return false;
            }
        }
        return true;
    }
    public static void Click(int x,int y){
        if(!SetCursorPos(x,y))throw new InvalidOperationException("Cannot position mouse");
        mouse_event(0x0002,0,0,0,UIntPtr.Zero);
        mouse_event(0x0004,0,0,0,UIntPtr.Zero);
    }
    public static void RightClick(int x,int y){
        if(!SetCursorPos(x,y))throw new InvalidOperationException("Cannot position mouse");
        mouse_event(0x0008,0,0,0,UIntPtr.Zero);
        mouse_event(0x0010,0,0,0,UIntPtr.Zero);
    }
    [DllImport("user32.dll")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr context);
    [DllImport("user32.dll")] public static extern IntPtr GetWindowDpiAwarenessContext(IntPtr h);
    [DllImport("user32.dll")] public static extern bool AreDpiAwarenessContextsEqual(IntPtr first, IntPtr second);
    [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
}
'@
}
if([WindowCapture]::SetThreadDpiAwarenessContext([IntPtr](-4)) -eq [IntPtr]::Zero){throw 'Cannot set per-monitor DPI awareness for screenshot capture'}
$script:ScreenshotDir=Join-Path (Split-Path -Parent $PSScriptRoot) 'artifacts\screenshots'
New-Item -ItemType Directory -Force $script:ScreenshotDir | Out-Null

function Activate-TestWindow($process) {
    $process.Refresh()
    if($process.MainWindowHandle -eq [IntPtr]::Zero){return $false}
    # Close the transient Start/Search panel if it is the active window
    # on a disposable CI runner. Do not send input to any other process.
    if($env:GITHUB_ACTIONS -eq 'true' -and $env:RUNNER_ENVIRONMENT -eq 'github-hosted'){
        $foreground=[WindowCapture]::ForegroundProcessId()
        $owner=Get-Process -Id $foreground -ErrorAction SilentlyContinue
        if($owner -and $owner.ProcessName -in @('SearchHost','StartMenuExperienceHost') -and
           [WindowCapture]::ForegroundProcessId() -eq $foreground){
            [System.Windows.Forms.SendKeys]::SendWait('{ESC}')
        }
    }
    return [WindowCapture]::Activate($process.MainWindowHandle)
}

function Assert-WindowDpiAwareness($process) {
    $process.Refresh()
    $handle=$process.MainWindowHandle
    if($handle -eq [IntPtr]::Zero){throw 'Window handle is missing for DPI validation'}
    $context=[WindowCapture]::GetWindowDpiAwarenessContext($handle)
    if(![WindowCapture]::AreDpiAwarenessContextsEqual($context,[IntPtr](-4))){throw 'Window does not use PerMonitorV2 DPI awareness'}
    $dpi=[WindowCapture]::GetDpiForWindow($handle)
    if(!$dpi){throw 'Cannot read the window DPI'}
    Write-Host "PASS PerMonitorV2 window DPI=$dpi; displays=$([System.Windows.Forms.Screen]::AllScreens.Count)"
}

function Save-WindowScreenshot($process,[string]$name,[int]$width=1200,[int]$height=780,$screen=[System.Windows.Forms.Screen]::PrimaryScreen) {
    if($script:ScreenshotPrefix){$name=$script:ScreenshotPrefix+$name}
    $process.Refresh()
    $h=$process.MainWindowHandle
    if($h -eq [IntPtr]::Zero){throw "Window handle is missing: $name"}
    $area=$screen.WorkingArea
    $width=[Math]::Min($width,$area.Width)
    $height=[Math]::Min($height,$area.Height)
    $deadline=[DateTime]::UtcNow.AddSeconds(8)
    do{
        if(![WindowCapture]::SetWindowPos($h,[IntPtr](-1),$area.Left,$area.Top,$width,$height,0x0040)){
            throw "Cannot position application window: $name"
        }
        Activate-TestWindow $process | Out-Null
        Start-Sleep -Milliseconds 600
        if([WindowCapture]::IsWindowUnobscured($h,[uint32]$process.Id)){break}
    }while([DateTime]::UtcNow -lt $deadline)
    if(![WindowCapture]::IsWindowUnobscured($h,[uint32]$process.Id)){
        [WindowCapture]::SetWindowPos($h,[IntPtr](-2),0,0,0,0,0x0013)|Out-Null
        $foreground=[WindowCapture]::ForegroundProcessId()
        $owner=Get-Process -Id $foreground -ErrorAction SilentlyContinue
        throw "Cannot capture unobscured application window: $name; foreground process=$($owner.ProcessName)"
    }
    $r=New-Object WindowCapture+Rect
    if(![WindowCapture]::GetWindowRect($h,[ref]$r)){throw "Cannot get window bounds: $name"}
    $w=$r.Right-$r.Left
    $hgt=$r.Bottom-$r.Top
    $bitmap=New-Object System.Drawing.Bitmap($w,$hgt)
    $g=[System.Drawing.Graphics]::FromImage($bitmap)
    try {
        $g.CopyFromScreen($r.Left,$r.Top,0,0,$bitmap.Size)
        $bitmap.Save((Join-Path $script:ScreenshotDir "$name.png"),[System.Drawing.Imaging.ImageFormat]::Png)
        # JPEG previews in the job log support remote visual inspection without artifact extraction.
        $memory=New-Object IO.MemoryStream
        try {
            $encoder=[System.Drawing.Imaging.ImageCodecInfo]::GetImageEncoders() | Where-Object {$_.MimeType -eq 'image/jpeg'} | Select-Object -First 1
            $parameters=New-Object System.Drawing.Imaging.EncoderParameters(1)
            $parameters.Param[0]=New-Object System.Drawing.Imaging.EncoderParameter([System.Drawing.Imaging.Encoder]::Quality,[long]75)
            $bitmap.Save($memory,$encoder,$parameters)
            $parameters.Dispose()
            $data=[Convert]::ToBase64String($memory.ToArray())
            Write-Host "SCREENSHOT_BEGIN $name $w $hgt"
            for($i=0;$i -lt $data.Length;$i+=3500){Write-Host ("SCREENSHOT_DATA " + $data.Substring($i,[Math]::Min(3500,$data.Length-$i)))}
            Write-Host "SCREENSHOT_END $name"
        } finally {$memory.Dispose()}
    } finally {
        $g.Dispose();$bitmap.Dispose()
        [WindowCapture]::SetWindowPos($process.MainWindowHandle,[IntPtr](-2),0,0,0,0,0x0013) | Out-Null
    }
}
