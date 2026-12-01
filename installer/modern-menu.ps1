# SPDX-License-Identifier: GPL-3.0-only
param(
    [Parameter(Mandatory=$true)][ValidateSet('enable','disable','register-user')][string]$Mode,
    [Parameter(Mandatory=$true)][ValidateSet('x64','arm64','other')][string]$Architecture,
    [Parameter(Mandatory=$true)][ValidateSet('32','64')][string]$RegistryView
)
$ErrorActionPreference='Stop'
$name='HSOS6Miyabi.WinArchiveFSPro.Explorer'
$package=Join-Path $PSScriptRoot "WinArchiveFSPro.Explorer-$Architecture.msix"
$view=if($RegistryView -eq '32'){[Microsoft.Win32.RegistryView]::Registry32}else{[Microsoft.Win32.RegistryView]::Registry64}
$base=[Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::LocalMachine,$view)
$marker='ExplorerPackageFamily'
function Remove-ExplorerPackage{
    foreach($p in @(Get-AppxProvisionedPackage -Online|Where-Object {$_.DisplayName -eq $name})){
        Remove-AppxProvisionedPackage -Online -PackageName $p.PackageName | Out-Null
    }
    foreach($p in @(Get-AppxPackage -AllUsers -Name $name)){
        Remove-AppxPackage -Package $p.PackageFullName -AllUsers
    }
    if(@(Get-AppxPackage -AllUsers -Name $name).Count -or
       @(Get-AppxProvisionedPackage -Online|Where-Object {$_.DisplayName -eq $name}).Count){
        throw 'Explorer package registration remains'
    }
    $key=$base.OpenSubKey('Software\WinArchiveFSPro',$true)
    if($key){try{$key.DeleteValue($marker,$false)}finally{$key.Dispose()}}
}
function Register-CurrentUser{
    if(!(Test-Path -LiteralPath $package -PathType Leaf)){throw 'Signed Explorer package is missing'}
    if(!@(Get-AppxPackage -Name $name).Count){Add-AppxPackage -Path $package}
    $installed=@(Get-AppxPackage -Name $name)
    if($installed.Count -ne 1){throw 'Explorer package is not registered for the current user'}
    return $installed[0]
}
try{
    if($Mode -eq 'register-user'){$null=Register-CurrentUser;return}
    if($Mode -eq 'disable'){Remove-ExplorerPackage;return}
    if(!(Test-Path -LiteralPath $package -PathType Leaf)){throw 'Signed Explorer package is missing'}
    # Preserve the current package if this installation is already registered and provisioned.
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $zip=[IO.Compression.ZipFile]::OpenRead($package)
    try{
        $entry=$zip.GetEntry('AppxManifest.xml')
        $reader=[IO.StreamReader]::new($entry.Open())
        try{[xml]$manifest=$reader.ReadToEnd()}finally{$reader.Dispose()}
    }finally{$zip.Dispose()}
    $identity=$manifest.Package.Identity
    if($identity.Name -ne $name -or $identity.ProcessorArchitecture -ne $Architecture){throw 'Unexpected Explorer package identity'}
    $installed=@(Get-AppxPackage -Name $name|Where-Object {
        $_.Publisher -eq $identity.Publisher -and $_.Version.ToString() -eq $identity.Version
    })
    $provisioned=@(Get-AppxProvisionedPackage -Online|Where-Object {
        $_.DisplayName -eq $name -and $_.Version.ToString() -eq $identity.Version
    })
    if($installed.Count -ne 1 -or $provisioned.Count -ne 1){
        Remove-ExplorerPackage
        try{
            Add-AppxPackage -Path $package
            Add-AppxProvisionedPackage -Online -PackagePath $package -SkipLicense | Out-Null
        }catch{
            Remove-ExplorerPackage
            throw
        }
    }
    $current=Register-CurrentUser
    if(!@(Get-AppxProvisionedPackage -Online|Where-Object {$_.DisplayName -eq $name}).Count){
        Remove-ExplorerPackage
        throw 'Explorer package could not be provisioned'
    }
    $key=$base.OpenSubKey('Software\WinArchiveFSPro',$true)
    if(!$key){Remove-ExplorerPackage;throw 'Application installation registry key is missing'}
    try{$key.SetValue($marker,$current.PackageFamilyName,[Microsoft.Win32.RegistryValueKind]::String)}finally{$key.Dispose()}
}catch{
    $log=Join-Path $env:LOCALAPPDATA 'WinArchiveFSPro\explorer-package.log'
    try{
        New-Item -ItemType Directory -Force (Split-Path -Parent $log)|Out-Null
        [IO.File]::WriteAllText($log,($_|Out-String),[Text.UTF8Encoding]::new($false))
    }catch{}
    throw
}finally{$base.Dispose()}
