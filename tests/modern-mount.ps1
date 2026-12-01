# SPDX-License-Identifier: GPL-3.0-only
param(
    [Parameter(Mandatory=$true)][string]$Distribution,
    [Parameter(Mandatory=$true)][string]$Harness,
    [Parameter(Mandatory=$true)][string]$MakeNsis,
    [ValidateSet('x64','arm64')][string]$Architecture='arm64'
)
$ErrorActionPreference='Stop'
$repo=(Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$Distribution=(Resolve-Path $Distribution).Path
$Harness=(Resolve-Path $Harness).Path
$name='HSOS6Miyabi.WinArchiveFSPro.Explorer'
$root=Join-Path ([IO.Path]::GetTempPath()) ('WinArchiveFSPro-modern-'+[guid]::NewGuid().ToString('N'))
$dist=Join-Path $root 'dist'
$setup=Join-Path $root 'Setup.exe'
$cert=$null
$install=$null
$drive=$null
$guiBefore=@()
$guiInvoked=$false
$base=[Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::LocalMachine,[Microsoft.Win32.RegistryView]::Registry64)
function Invoke-Checked([string]$Executable,[string[]]$Arguments){
    & $Executable @Arguments
    if($LASTEXITCODE){throw "$Executable failed ($LASTEXITCODE): $($Arguments -join ' ')"}
}
function Install-Product([string[]]$Arguments){
    $p=Start-Process $setup -ArgumentList $Arguments -Wait -PassThru
    if($p.ExitCode){throw "Installer failed: $($p.ExitCode)"}
}
function Assert-Package([bool]$present){
    $installed=@(Get-AppxPackage -Name $name)
    $allUsers=@(Get-AppxPackage -AllUsers -Name $name)
    $provisioned=@(Get-AppxProvisionedPackage -Online|Where-Object {$_.DisplayName -eq $name})
    if($present){
        if($installed.Count -ne 1 -or $allUsers.Count -ne 1 -or $provisioned.Count -ne 1){throw 'Explorer package was not registered and provisioned'}
        if($installed[0].Architecture.ToString() -ne $Architecture){throw 'Incorrect Explorer package architecture'}
        $manifest=Get-AppxPackageManifest -Package $installed[0].PackageFullName
        $items=@($manifest.SelectNodes("//*[local-name()='FileExplorerContextMenus']/*[local-name()='ItemType']"))
        $nsi=Get-Content (Join-Path $repo 'installer\WinArchiveFSPro.nsi') -Raw
        $expected=@([regex]::Matches($nsi,'!insertmacro RegisterExtension "([^"]+)" [01]')|ForEach-Object {$_.Groups[1].Value})
        if(($items.Type -join ',') -ne ($expected -join ',')){throw 'MSIX registrations do not match the supported archive formats'}
    }elseif($installed.Count -or $allUsers.Count -or $provisioned.Count){throw 'Explorer package remains registered or provisioned'}
}
try{
    if(@(Get-AppxPackage -AllUsers -Name $name).Count){throw 'Run this test on a clean Windows installation'}
    New-Item -ItemType Directory -Force $root,"$root\source","$root\folder.zip"|Out-Null
    Copy-Item -LiteralPath $Distribution -Destination $dist -Recurse
    $cert=New-SelfSignedCertificate -Type CodeSigningCert -Subject 'CN=WinArchiveFSPro CI Explorer Package' -CertStoreLocation Cert:\CurrentUser\My -NotAfter (Get-Date).AddDays(1)
    Export-Certificate -Cert $cert -FilePath "$root\ci.cer"|Out-Null
    Import-Certificate -FilePath "$root\ci.cer" -CertStoreLocation Cert:\LocalMachine\TrustedPeople|Out-Null
    $package=Join-Path $dist "WinArchiveFSPro.Explorer-$Architecture.msix"
    & (Join-Path $repo 'scripts\build-explorer-package.ps1') -AppDirectory $dist -Architecture $Architecture -CertificateThumbprint $cert.Thumbprint -Output $package -DevelopmentCertificate
    $props=([xml](Get-Content (Join-Path $repo 'Directory.Build.props') -Raw)).Project.PropertyGroup
    Invoke-Checked $MakeNsis @("/DPRODUCT_VERSION=$($props.Version)","/DWINFSP_MIN_VERSION=$($props.WinFspRuntimeVersion).0","/DPRODUCT_ARCH=$Architecture","/DDIST_DIR=$dist","/DSETUP_OUTPUT=$setup",(Join-Path $repo 'installer\WinArchiveFSPro.nsi'))
    Install-Product @('/S','/LANG=1033','/MOUNTMENU=0')
    $key=$base.OpenSubKey('Software\WinArchiveFSPro')
    if(!$key){throw 'Installation registry key is missing'}
    try{$install=$key.GetValue('InstallDir')}finally{$key.Dispose()}
    $app=Join-Path $install 'app'
    $cli=Join-Path $app 'archivefs.exe'
    $dll=Join-Path $app 'WinArchiveFSPro.ExplorerCommand.dll'
    Assert-Package $false
    & (Join-Path $PSScriptRoot 'mount-menu.ps1') -AppDirectory $app -State Absent
    Install-Product @('/S','/LANG=1033')
    Assert-Package $false
    & (Join-Path $PSScriptRoot 'mount-menu.ps1') -AppDirectory $app -State Absent
    Install-Product @('/S','/LANG=1033','/MOUNTMENU=1')
    Assert-Package $true
    & (Join-Path $PSScriptRoot 'mount-menu.ps1') -AppDirectory $app -State Registered
    [IO.File]::WriteAllText("$root\source\payload.txt",'Windows 11 mount command test')
    [IO.File]::WriteAllText("$root\unrelated.txt",'unsupported')
    $image=Join-Path $root 'mount image.squashfs'
    Invoke-Checked $cli @('pack',"$root\source",$image,'zstd')
    Invoke-Checked $Harness @('dll',$dll,$image,"$root\unrelated.txt","$root\folder.zip")
    Invoke-Checked $Harness @('package',$dll,$image,"$root\unrelated.txt","$root\folder.zip")
    $zip=Join-Path $root 'supported.zip'
    Compress-Archive -Path "$root\source\payload.txt" -DestinationPath $zip
    Invoke-Checked $Harness @('package',$dll,$zip,"$root\unrelated.txt","$root\folder.zip")
    $before=@([IO.DriveInfo]::GetDrives()|ForEach-Object Name)
    $guiBefore=@(Get-Process WinArchiveFSPro -ErrorAction SilentlyContinue|ForEach-Object Id)
    $guiInvoked=$true
    # Keep Explorer open until the command has mounted the archive and its
    # contents are readable through the new filesystem.
    $drive=& (Join-Path $PSScriptRoot 'modern-mount-ui.ps1') -Image $image -VerifyInvocation {
        $deadline=[DateTime]::UtcNow.AddSeconds(60)
        do{
            foreach($d in [IO.DriveInfo]::GetDrives()){
                if($d.Name -notin $before -and [IO.File]::Exists($d.Name+'payload.txt')){
                    if([IO.File]::ReadAllText($d.Name+'payload.txt') -ne 'Windows 11 mount command test'){
                        throw 'Mounted payload differs from the archive'
                    }
                    return $d.Name
                }
            }
            Start-Sleep -Milliseconds 250
        }while([DateTime]::UtcNow -lt $deadline)
        throw 'Packaged Explorer command did not mount and read the archive'
    }
    if(!$drive){throw 'Mounted drive was not returned'}
    Invoke-Checked $cli @('eject',$drive.Substring(0,2))
    $drive=$null
    foreach($p in @(Get-Process WinArchiveFSPro -ErrorAction SilentlyContinue|Where-Object {$_.Id -notin $guiBefore})){
        $p.CloseMainWindow()|Out-Null
        if(!$p.WaitForExit(10000)){$p.Kill();$p.WaitForExit()}
    }
    $guiInvoked=$false
    Invoke-Checked $cli @('mount-menu','disable')
    Assert-Package $false
    & (Join-Path $PSScriptRoot 'mount-menu.ps1') -AppDirectory $app -State Absent
    Invoke-Checked $Harness @('disabled',$dll,$image,"$root\unrelated.txt","$root\folder.zip")
    Invoke-Checked $cli @('mount-menu','disable')
    Invoke-Checked $cli @('mount-menu','enable')
    Assert-Package $true
    Invoke-Checked $cli @('mount-menu','enable')
    Assert-Package $true
    Install-Product @('/S','/LANG=1033')
    Assert-Package $true
    $p=Start-Process (Join-Path $install 'Uninstall.exe') -ArgumentList '/S' -Wait -PassThru
    if($p.ExitCode){throw "Uninstaller failed: $($p.ExitCode)"}
    $install=$null
    Assert-Package $false
    & (Join-Path $PSScriptRoot 'mount-menu.ps1') -State Removed
    Write-Host 'PASS signed Windows 11 package, native COM activation, actual Explorer menu mount, installation choices, repeated registration, upgrade and uninstall'
}finally{
    if($drive -and $install){& (Join-Path $install 'app\archivefs.exe') eject $drive.Substring(0,2)}
    if($guiInvoked){
        foreach($p in @(Get-Process WinArchiveFSPro -ErrorAction SilentlyContinue|Where-Object {$_.Id -notin $guiBefore})){
            $p.CloseMainWindow()|Out-Null
            if(!$p.WaitForExit(10000)){$p.Kill();$p.WaitForExit()}
        }
    }
    if($install -and (Test-Path (Join-Path $install 'Uninstall.exe'))){
        $p=Start-Process (Join-Path $install 'Uninstall.exe') -ArgumentList '/S' -Wait -PassThru
        if($p.ExitCode){Write-Warning "Cleanup uninstaller exit $($p.ExitCode)"}
    }
    foreach($p in @(Get-AppxProvisionedPackage -Online|Where-Object {$_.DisplayName -eq $name})){Remove-AppxProvisionedPackage -Online -PackageName $p.PackageName|Out-Null}
    foreach($p in @(Get-AppxPackage -AllUsers -Name $name)){Remove-AppxPackage -AllUsers -Package $p.PackageFullName}
    if($cert){
        Remove-Item -LiteralPath "Cert:\LocalMachine\TrustedPeople\$($cert.Thumbprint)" -ErrorAction SilentlyContinue
        Remove-Item -LiteralPath "Cert:\CurrentUser\My\$($cert.Thumbprint)" -ErrorAction SilentlyContinue
    }
    $base.Dispose()
    Remove-Item -LiteralPath $root -Recurse -Force -ErrorAction SilentlyContinue
}
