# SPDX-License-Identifier: GPL-3.0-only
param([Parameter(Mandatory=$true)][string]$BuildDirectory)
$ErrorActionPreference='Stop'
$repo=(Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$build=(Resolve-Path -LiteralPath $BuildDirectory).Path
$name='HSOS6Miyabi.WinArchiveFSPro.Explorer'
$root=Join-Path $env:USERPROFILE ('ArchiveFSExplorerIsolated-'+[guid]::NewGuid().ToString('N'))
$app=Join-Path $root 'app'
$cert=$null
$registered=$false
$base=[Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::LocalMachine,[Microsoft.Win32.RegistryView]::Registry64)
$prefix='Software\Classes\SystemFileAssociations'
$extensions=@([regex]::Matches((Get-Content (Join-Path $repo 'installer/WinArchiveFSPro.nsi') -Raw),'!insertmacro RegisterExtension "([^"]+)" [01]')|ForEach-Object {$_.Groups[1].Value})
function Invoke-Checked([string]$executable,[string[]]$arguments){
    & $executable @arguments
    if($LASTEXITCODE){throw "$executable failed: $LASTEXITCODE"}
}
function Assert-Package([bool]$present){
    $installed=@(Get-AppxPackage -Name $name)
    $all=@(Get-AppxPackage -AllUsers -Name $name)
    $provisioned=@(Get-AppxProvisionedPackage -Online|Where-Object {$_.DisplayName -eq $name})
    if($present){
        if($installed.Count -ne 1 -or $all.Count -ne 1 -or $provisioned.Count -ne 1){throw 'Explorer package not fully registered'}
        $manifest=Get-AppxPackageManifest -Package $installed[0].PackageFullName
        $items=@($manifest.SelectNodes("//*[local-name()='FileExplorerContextMenus']/*[local-name()='ItemType']"))
        if(($items.Type -join ',') -ne ($extensions -join ',')){throw 'Wrong package extension list'}
    }elseif($installed.Count -or $all.Count -or $provisioned.Count){throw 'Explorer package remains registered'}
}
try{
    if($base.OpenSubKey('Software\WinArchiveFSPro') -or @(Get-AppxPackage -AllUsers -Name $name).Count){
        throw 'Focused test requires a clean Windows runner'
    }
    New-Item -ItemType Directory -Force $root,"$root\folder.zip"|Out-Null
    Copy-Item -LiteralPath $build -Destination $app -Recurse
    $cert=New-SelfSignedCertificate -Type CodeSigningCert -Subject 'CN=WinArchiveFSPro isolated CI test' -CertStoreLocation Cert:\CurrentUser\My -NotAfter (Get-Date).AddDays(1)
    Export-Certificate -Cert $cert -FilePath "$root\ci.cer"|Out-Null
    Import-Certificate -FilePath "$root\ci.cer" -CertStoreLocation Cert:\LocalMachine\TrustedPeople|Out-Null
    $package=Join-Path $app 'WinArchiveFSPro.Explorer-arm64.msix'
    & (Join-Path $repo 'scripts/build-explorer-package.ps1') -AppDirectory $app -Architecture arm64 -CertificateThumbprint $cert.Thumbprint -Output $package -DevelopmentCertificate
    $key=$base.CreateSubKey('Software\WinArchiveFSPro')
    $registered=$true
    try{
        $key.SetValue('InstallDir',$root)
        $key.SetValue('InstallerLanguage',1033,[Microsoft.Win32.RegistryValueKind]::DWord)
    }finally{$key.Dispose()}
    foreach($ext in $extensions){
        $key=$base.CreateSubKey("$prefix\$ext\shell\WinArchiveFSPro.Mount\command")
        try{$key.SetValue('',('"'+(Join-Path $app 'WinArchiveFSPro.exe')+'" --mount "%1"'))}finally{$key.Dispose()}
    }
    $script=Join-Path $app 'modern-menu.ps1'
    & $script -Mode enable -Architecture arm64 -RegistryView 64
    Assert-Package $true
    $image=Join-Path $root 'mount image.squashfs'
    [IO.File]::WriteAllText($image,'Shell command invocation test')
    [IO.File]::WriteAllText("$root\unrelated.txt",'unsupported')
    $harness=Join-Path $app 'archivefs-modern-mount-test.exe'
    $dll=Join-Path $app 'WinArchiveFSPro.ExplorerCommand.dll'
    Invoke-Checked $harness @('dll',$dll,$image,"$root\unrelated.txt","$root\folder.zip")
    Invoke-Checked $harness @('package',$dll,$image,"$root\unrelated.txt","$root\folder.zip")
    $marker=Join-Path $app 'mount-invocation.txt'
    $target=Join-Path $app 'WinArchiveFSPro.exe'
    Invoke-Checked $target @('--mount',$image)
    if(!(Test-Path $marker) -or [IO.File]::ReadAllText($marker) -ne $image){throw 'Direct launch of isolated target failed'}
    Remove-Item -LiteralPath $marker -Force
    Invoke-Checked $harness @('invoke',$dll,$image,"$root\unrelated.txt","$root\folder.zip")
    function Assert-Invocation{
        $deadline=[DateTime]::UtcNow.AddSeconds(30)
        do{
            if(Test-Path $marker){
                try{if([IO.File]::ReadAllText($marker) -eq $image){return}}catch{}
            }
            Start-Sleep -Milliseconds 200
        }while([DateTime]::UtcNow -lt $deadline)
        if(Test-Path $marker){throw "Explorer command forwarded '$([IO.File]::ReadAllText($marker))'; expected '$image'"}
        throw "Explorer command did not create its invocation file at $marker"
    }
    Assert-Invocation
    Remove-Item -LiteralPath $marker -Force
    & (Join-Path $PSScriptRoot 'modern-mount-ui.ps1') -Image $image -VerifyInvocation {Assert-Invocation}
    & $script -Mode enable -Architecture arm64 -RegistryView 64
    Assert-Package $true
    & $script -Mode disable -Architecture arm64 -RegistryView 64
    Assert-Package $false
    Write-Host 'PASS actual Windows 11 menu and package deployment; selected filename forwarded to isolated target'
}finally{
    if($registered){
        try{& (Join-Path $app 'modern-menu.ps1') -Mode disable -Architecture arm64 -RegistryView 64}catch{Write-Warning $_}
        foreach($ext in $extensions){$base.DeleteSubKeyTree("$prefix\$ext\shell\WinArchiveFSPro.Mount",$false)}
        $base.DeleteSubKeyTree('Software\WinArchiveFSPro',$false)
    }
    if($cert){
        Remove-Item -LiteralPath "Cert:\LocalMachine\TrustedPeople\$($cert.Thumbprint)" -ErrorAction SilentlyContinue
        Remove-Item -LiteralPath "Cert:\CurrentUser\My\$($cert.Thumbprint)" -ErrorAction SilentlyContinue
    }
    $base.Dispose()
    Remove-Item -LiteralPath $root -Recurse -Force -ErrorAction SilentlyContinue
}
