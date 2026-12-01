# SPDX-License-Identifier: GPL-3.0-only
param(
    [string]$AppDirectory,
    [ValidateSet('Registered','Absent','Removed')][string]$State='Registered',
    [switch]$Exercise
)
$ErrorActionPreference='Stop'
$repo=Split-Path -Parent $PSScriptRoot
$setup=Get-Content (Join-Path $repo 'installer/WinArchiveFSPro.nsi') -Raw
$extensions=@([regex]::Matches($setup,'!insertmacro RegisterExtension "([^"]+)" [01]')|ForEach-Object {$_.Groups[1].Value})
$cleanup=@([regex]::Matches($setup,'!insertmacro UnregisterExtension "([^"]+)"')|ForEach-Object {$_.Groups[1].Value})
if(!$extensions.Count -or ($extensions -join ',') -ne ($cleanup -join ',')){throw 'Installer format registration and cleanup differ'}
$base=[Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::LocalMachine,[Microsoft.Win32.RegistryView]::Registry64)
if($State -ne 'Removed'){
    $AppDirectory=(Resolve-Path $AppDirectory).Path
    $cli=Join-Path $AppDirectory 'archivefs.exe'
    $gui=Join-Path $AppDirectory 'WinArchiveFSPro.exe'
    $expected='"'+$gui+'" --mount "%1"'
    $expectedIcon='"'+(Join-Path $AppDirectory 'Assets\app-icon.ico')+'",0'
}
function Assert-Menu([string]$expectedState){
    foreach($ext in $extensions){
        $parent='Software\Classes\SystemFileAssociations\'+$ext+'\shell\'
        $key=$base.OpenSubKey($parent+'WinArchiveFSPro.Mount')
        if($expectedState -eq 'Registered'){
            if(!$key){throw "Missing Mount menu for $ext"}
            try{
                $command=$key.OpenSubKey('command')
                if(!$command){throw "Missing Mount command for $ext"}
                try{
                    if($command.GetValue('') -ne $expected -or
                        $key.GetValue('Icon') -ne $expectedIcon -or
                        $key.GetValue('MultiSelectModel') -ne 'Single' -or
                        [string]::IsNullOrEmpty([string]$key.GetValue(''))){
                        throw "Incorrect Mount menu for $ext"
                    }
                }finally{$command.Dispose()}
            }finally{$key.Dispose()}
        }elseif($key){$key.Dispose();throw "Mount menu was not removed for $ext"}
        if($expectedState -ne 'Removed'){
            foreach($other in @('Browse','Extract','Unc')){
                $otherKey=$base.OpenSubKey($parent+'WinArchiveFSPro.'+$other)
                if(!$otherKey){throw "Other context menu was changed: $ext / $other"}
                $otherKey.Dispose()
            }
        }
    }
    foreach($ext in @('.txt','.exe','.vmdk','.qcow2')){
        $key=$base.OpenSubKey('Software\Classes\SystemFileAssociations\'+$ext+'\shell\WinArchiveFSPro.Mount')
        if($key){$key.Dispose();throw "Mount menu registered for unsupported extension $ext"}
    }
    if($expectedState -ne 'Removed'){
        $reported=& $cli mount-menu status
        if($LASTEXITCODE -ne 0 -or $reported -ne $expectedState.ToLowerInvariant()){
            throw "CLI registry state differs from expected state: $reported / $expectedState"
        }
    }
}
function Wait-Until([scriptblock]$condition,[string]$description){
    $until=[DateTime]::UtcNow.AddSeconds(60)
    $lastError=''
    do{
        try{$result=& $condition;if($result){return $result}}catch{$lastError=$_.Exception.Message}
        Start-Sleep -Milliseconds 200
    }while([DateTime]::UtcNow -lt $until)
    throw "Timeout: $description. $lastError"
}
function Find-Control($window,[string]$id){
    $condition=New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::AutomationIdProperty,$id)
    return $window.FindFirst([System.Windows.Automation.TreeScope]::Descendants,$condition)
}
try{
    Assert-Menu $State
    if($Exercise){
        if($State -ne 'Registered'){throw 'Exercise requires an installed, registered application'}
        Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes
        $p=Start-Process $gui -WorkingDirectory $AppDirectory -PassThru
        try{
            $root=[System.Windows.Automation.AutomationElement]::RootElement
            $condition=New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ProcessIdProperty,$p.Id)
            $w=Wait-Until {
                $p.Refresh()
                if($p.HasExited){throw "Application exited with code $($p.ExitCode)"}
                if($p.MainWindowHandle -ne [IntPtr]::Zero){
                    $window=[System.Windows.Automation.AutomationElement]::FromHandle($p.MainWindowHandle)
                    if($window -and (Find-Control $window 'MountImage')){return $window}
                }
                foreach($window in $root.FindAll([System.Windows.Automation.TreeScope]::Children,$condition)){
                    if(Find-Control $window 'MountImage'){return $window}
                }
            } 'application window'
            $nav=Find-Control $w 'NavTools'
            $selection=$null
            if($nav.TryGetCurrentPattern([System.Windows.Automation.SelectionItemPattern]::Pattern,[ref]$selection)){
                $selection.Select()
            }else{$nav.GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern).Invoke()}
            $remove=Wait-Until {$c=Find-Control $w 'RemoveMountMenu';if($c -and $c.Current.IsEnabled){return $c}} 'remove Mount menu button'
            $remove.GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern).Invoke()
            $register=Wait-Until {$c=Find-Control $w 'RegisterMountMenu';if($c -and $c.Current.IsEnabled){return $c}} 'register Mount menu button after removal'
            Assert-Menu 'Absent'
            $register.GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern).Invoke()
            $null=Wait-Until {$c=Find-Control $w 'RemoveMountMenu';if($c -and $c.Current.IsEnabled){return $c}} 'remove Mount menu button after registration'
            Assert-Menu 'Registered'
            Write-Host 'PASS GUI removes and registers Mount command'
        }finally{
            if(!$p.HasExited){
                $p.CloseMainWindow()|Out-Null
                if(!$p.WaitForExit(10000)){$p.Kill();$p.WaitForExit()}
            }
            $p.Dispose()
        }
        & $cli mount-menu enable
        if($LASTEXITCODE){throw 'Repeated registration failed'}
        Assert-Menu 'Registered'
        & $cli mount-menu disable
        if($LASTEXITCODE){throw 'CLI removal failed'}
        & $cli mount-menu disable
        if($LASTEXITCODE){throw 'Repeated removal failed'}
        Assert-Menu 'Absent'
        & $cli mount-menu enable
        if($LASTEXITCODE){throw 'CLI registration failed'}
        Assert-Menu 'Registered'
        Write-Host 'PASS idempotent registration and removal'
    }
    Write-Host "PASS Mount menu state $State for $($extensions.Count) registered formats"
}finally{$base.Dispose()}
