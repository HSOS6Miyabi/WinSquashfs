# SPDX-License-Identifier: GPL-3.0-only
[CmdletBinding()]
param([Parameter(Mandatory)][string]$Driver,[Parameter(Mandatory)][string]$TestExecutable)
$ErrorActionPreference='Stop'
if($env:GITHUB_ACTIONS -ne 'true' -or $env:RUNNER_ENVIRONMENT -ne 'github-hosted'){
    throw 'The native driver integration test requires a disposable GitHub-hosted runner'
}
$boot=bcdedit.exe /enum '{current}'|Out-String
if($LASTEXITCODE -or $boot -notmatch '(?im)^\s*testsigning\s+Yes\s*$'){
    throw 'Windows test signing must already be enabled on this runner'
}
$Driver=(Resolve-Path -LiteralPath $Driver).Path
$TestExecutable=(Resolve-Path -LiteralPath $TestExecutable).Path
$services=@(Get-CimInstance Win32_SystemDriver | Where-Object {$_.Name -match '^WinFsp(?:\+[\w.-]+)?$'})
if($services.Count -ne 1){throw 'Expected one WinFsp driver service on the test machine'}
$service=$services[0].Name
$key="HKLM:\SYSTEM\CurrentControlSet\Services\$service"
$originalPath=(Get-Item $key).GetValue('ImagePath',$null,[Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames)
if(!$originalPath -or $originalPath -notmatch '(?i)winfsp-a64\.sys"?$'){throw 'Unexpected installed ARM64 driver path'}
$wasRunning=$services[0].State -eq 'Running'
$reg=(Get-ItemProperty 'HKLM:\SOFTWARE\WOW6432Node\WinFsp' -ErrorAction SilentlyContinue).InstallDir
if(!$reg){$reg=(Get-ItemProperty 'HKLM:\SOFTWARE\WinFsp' -ErrorAction SilentlyContinue).InstallDir}
if(!$reg){throw 'WinFsp installation directory is missing'}
$tools=@(Get-ChildItem -LiteralPath $reg -Filter 'fsptool-a64.exe' -Recurse -File)
if($tools.Count -ne 1){throw 'Expected one installed ARM64 WinFsp tool'}
$tool=$tools[0].FullName
$cert=$null
$changed=$false
function Stop-TestDriver {
    $state=(Get-CimInstance Win32_SystemDriver | Where-Object Name -eq $service).State
    if($state -eq 'Running'){
        & $tool unload
        if($LASTEXITCODE){throw 'WinFsp refused to unload'}
    }
    for($i=0;$i -lt 30;$i++){
        if((Get-CimInstance Win32_SystemDriver | Where-Object Name -eq $service).State -eq 'Stopped'){return}
        Start-Sleep -Seconds 1
    }
    throw 'WinFsp service did not stop'
}
function Set-DriverPath([string]$path){
    & sc.exe config $service 'binPath=' $path
    if($LASTEXITCODE){throw 'WinFsp driver path update failed'}
}
try{
    $cert=New-SelfSignedCertificate -Type CodeSigningCert -Subject 'CN=ArchiveFS disposable ODX kernel test' -CertStoreLocation Cert:\LocalMachine\My -KeyAlgorithm RSA -KeyLength 2048 -HashAlgorithm SHA256 -NotAfter (Get-Date).AddDays(1)
    $cer=Join-Path (Split-Path -Parent $Driver) 'odx-test.cer'
    Export-Certificate -Cert $cert -FilePath $cer|Out-Null
    Import-Certificate -FilePath $cer -CertStoreLocation Cert:\LocalMachine\Root|Out-Null
    Import-Certificate -FilePath $cer -CertStoreLocation Cert:\LocalMachine\TrustedPublisher|Out-Null
    & signtool.exe sign /v /fd SHA256 /sm /sha1 $cert.Thumbprint $Driver
    if($LASTEXITCODE -or (Get-AuthenticodeSignature $Driver).Status -ne 'Valid'){throw 'Test driver signature failed'}
    Stop-TestDriver
    Set-DriverPath ('\??\'+$Driver)
    $changed=$true
    & sc.exe start $service
    if($LASTEXITCODE){throw 'The test-signed WinFsp driver did not start'}
    $env:ARCHIVEFS_TEST_NATIVE_ODX='1'
    $env:ARCHIVEFS_TEST_ODX_TRACE='1'
    & python -u (Join-Path $PSScriptRoot '../cpp/tests/remote_servers.py') $TestExecutable --s3-winfsp
    if($LASTEXITCODE){throw 'Native ODX integration failed'}
    Write-Host 'PASS standard Windows ODX control integration'
}finally{
    Remove-Item Env:\ARCHIVEFS_TEST_NATIVE_ODX,Env:\ARCHIVEFS_TEST_ODX_TRACE -ErrorAction SilentlyContinue
    if($changed){
        Stop-TestDriver
        Set-DriverPath $originalPath
        if($wasRunning){
            & sc.exe start $service
            if($LASTEXITCODE){throw 'Cannot restore original WinFsp driver'}
        }
    }
    if($cert){
        foreach($store in @('Root','TrustedPublisher','My')){
            Remove-Item -LiteralPath "Cert:\LocalMachine\$store\$($cert.Thumbprint)" -Force -ErrorAction SilentlyContinue
        }
    }
}
