# SPDX-License-Identifier: GPL-3.0-only
param([Parameter(Mandatory=$true)][ValidateSet('enable','disable')][string]$Mode)
$ErrorActionPreference='Stop'
$name='HSOS6Miyabi.WinArchiveFSPro.Explorer'
$package=Join-Path $PSScriptRoot 'WinArchiveFSPro.Explorer.msix'
function Remove-ExplorerPackage {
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
}
if($Mode -eq 'disable'){
    Remove-ExplorerPackage
    return
}
if(!(Test-Path -LiteralPath $package -PathType Leaf)){throw 'Signed Explorer package is missing'}
# Install the signed package for the current account and provision it for other users.
# Windows validates the signature and package publisher. No certificates are imported.
Remove-ExplorerPackage
Add-AppxPackage -Path $package
try{
    Add-AppxProvisionedPackage -Online -PackagePath $package -SkipLicense | Out-Null
}catch{
    Remove-ExplorerPackage
    throw
}
if(!@(Get-AppxPackage -Name $name).Count -or
   !@(Get-AppxProvisionedPackage -Online|Where-Object {$_.DisplayName -eq $name}).Count){
    Remove-ExplorerPackage
    throw 'Explorer package could not be registered and provisioned'
}
