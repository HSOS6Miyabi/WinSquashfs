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
    [StructLayout(LayoutKind.Sequential, CharSet=CharSet.Unicode)]
    public struct DisplayMode {
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst=32)] public string DeviceName;
        public ushort SpecVersion, DriverVersion, Size, DriverExtra;
        public uint Fields;
        public int X, Y;
        public uint Orientation, FixedOutput;
        public short Color, Duplex, YResolution, TTOption, Collate;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst=32)] public string FormName;
        public ushort LogPixels;
        public uint BitsPerPixel, Width, Height, DisplayFlags, Frequency;
        public uint ICMMethod, ICMIntent, MediaType, DitherType, Reserved1, Reserved2, PanningWidth, PanningHeight;
    }
    [DllImport("user32.dll", CharSet=CharSet.Unicode)]
    private static extern bool EnumDisplaySettings(string device, int mode, ref DisplayMode settings);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)]
    private static extern int ChangeDisplaySettings(ref DisplayMode settings, uint flags);
    private static DisplayMode NewMode(){
        return new DisplayMode { Size=(ushort)Marshal.SizeOf(typeof(DisplayMode)) };
    }
    public static bool TryUseCompactDesktop(out DisplayMode original){
        original=NewMode();
        if(!EnumDisplaySettings(null,-1,ref original))return false;
        var modes=new System.Collections.Generic.List<DisplayMode>();
        for(int i=0;i<1024;i++){
            var m=NewMode();
            if(!EnumDisplaySettings(null,i,ref m))break;
            if(m.Width>=1000&&m.Width<=1280&&m.Height>=600&&m.Height<=800&&
                m.BitsPerPixel==original.BitsPerPixel&&m.Width<original.Width)modes.Add(m);
        }
        modes.Sort((a,b)=>(a.Width*a.Height).CompareTo(b.Width*b.Height));
        foreach(var candidate in modes){
            var m=candidate;
            if(ChangeDisplaySettings(ref m,2)==0&&ChangeDisplaySettings(ref m,0)==0)return true;
        }
        return false;
    }
    public static bool RestoreDesktop(DisplayMode original){
        return ChangeDisplaySettings(ref original,0)==0;
    }
    public static string TryExpandDesktop(){
        var current=NewMode();
        if(!EnumDisplaySettings(null,-1,ref current))return "Current display mode unavailable";
        if(current.Width>=1600&&current.Height>=900)return "Display already supports wide captures";
        var modes=new System.Collections.Generic.List<DisplayMode>();
        for(int i=0;i<1024;i++){
            var m=NewMode();
            if(!EnumDisplaySettings(null,i,ref m))break;
            if(m.Width>=1600&&m.Height>=900&&m.Width<=2560&&m.Height<=1440&&m.BitsPerPixel==current.BitsPerPixel)modes.Add(m);
        }
        modes.Sort((a,b)=>(a.Width*a.Height).CompareTo(b.Width*b.Height));
        foreach(var candidate in modes){
            var m=candidate;
            if(ChangeDisplaySettings(ref m,2)==0&&ChangeDisplaySettings(ref m,0)==0)
                return "Changed display to "+m.Width+" x "+m.Height;
        }
        return "No supported wide display mode; current "+current.Width+" x "+current.Height;
    }
}
'@
}
if([WindowCapture]::SetThreadDpiAwarenessContext([IntPtr](-4)) -eq [IntPtr]::Zero){throw 'Cannot set per-monitor DPI awareness for screenshot capture'}
if($env:GITHUB_ACTIONS -eq 'true' -and $env:RUNNER_ENVIRONMENT -eq 'github-hosted'){
    Write-Host ([WindowCapture]::TryExpandDesktop())
    Start-Sleep -Milliseconds 300
}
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

function Save-WindowScreenshot($process,[string]$name,[int]$width=1200,[int]$height=780,$screen=[System.Windows.Forms.Screen]::PrimaryScreen,[switch]$PreserveSize) {
    if($script:ScreenshotPrefix){$name=$script:ScreenshotPrefix+$name}
    $process.Refresh()
    $h=$process.MainWindowHandle
    if($h -eq [IntPtr]::Zero){throw "Window handle is missing: $name"}
    $area=$screen.WorkingArea
    if(!$PreserveSize){
        $requestedWidth=$width;$requestedHeight=$height
        $width=[Math]::Min($width,$area.Width)
        $height=[Math]::Min($height,$area.Height)
        if($width -ne $requestedWidth -or $height -ne $requestedHeight){
            Write-Host "Capture $name limited by display working area: requested ${requestedWidth}x${requestedHeight}; actual ${width}x${height}"
        }
    }
    $deadline=[DateTime]::UtcNow.AddSeconds(8)
    do{
        $flags=if($PreserveSize){0x0043}else{0x0040}
        if(![WindowCapture]::SetWindowPos($h,[IntPtr](-1),$area.Left,$area.Top,$width,$height,$flags)){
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
