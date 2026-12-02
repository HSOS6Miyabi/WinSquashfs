# SPDX-License-Identifier: GPL-3.0-only
param([Parameter(Mandatory=$true)][string]$Setup)
$ErrorActionPreference='Stop'
. (Join-Path $PSScriptRoot 'screenshots.ps1')
$Setup=(Resolve-Path -LiteralPath $Setup).Path
foreach($lang in @(@{Id=1033;Name='en-US'},@{Id=2052;Name='zh-CN'})){
    $p=Start-Process -FilePath $Setup -ArgumentList "/LANG=$($lang.Id)" -PassThru
    try{
        $deadline=[DateTime]::UtcNow.AddSeconds(30)
        do{
            $p.Refresh()
            if($p.HasExited){throw "Installer exited before displaying welcome page: $($lang.Name)"}
            if($p.MainWindowHandle -ne [IntPtr]::Zero -and $p.MainWindowTitle -like '*WinArchiveFSPro*'){break}
            Start-Sleep -Milliseconds 200
        }while([DateTime]::UtcNow -lt $deadline)
        if($p.MainWindowHandle -eq [IntPtr]::Zero -or $p.MainWindowTitle -notlike '*WinArchiveFSPro*'){throw "Installer welcome page missing: $($lang.Name)"}
        Assert-WindowDpiAwareness $p
        $bounds=New-Object WindowCapture+Rect
        if(![WindowCapture]::GetWindowRect($p.MainWindowHandle,[ref]$bounds)){throw 'Cannot measure installer window'}
        Save-WindowScreenshot $p ("installer-welcome-"+$lang.Name) ($bounds.Right-$bounds.Left) ($bounds.Bottom-$bounds.Top)
    }finally{
        if(!$p.HasExited){
            $p.CloseMainWindow()|Out-Null
            if(!$p.WaitForExit(5000)){$p.Kill();$p.WaitForExit()}
        }
        $p.Dispose()
    }
}
Write-Host 'PASS localized installer welcome windows'
