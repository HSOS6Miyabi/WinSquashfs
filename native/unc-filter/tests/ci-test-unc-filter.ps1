# SPDX-License-Identifier: GPL-3.0-only
[CmdletBinding()]
param([Parameter(Mandatory)][string]$Driver,[Parameter(Mandatory)][string]$AppDirectory)
$ErrorActionPreference='Stop'
if($env:GITHUB_ACTIONS -ne 'true' -or $env:RUNNER_ENVIRONMENT -ne 'github-hosted'){
    throw 'The disposable driver test can run only on a GitHub-hosted runner'
}
$boot=bcdedit.exe /enum '{current}' | Out-String
if($LASTEXITCODE -or $boot -notmatch '(?im)^\s*testsigning\s+Yes\s*$'){
    throw 'This runner must already have Windows test signing enabled; boot policy will not be changed'
}
$Driver=(Resolve-Path -LiteralPath $Driver).Path
$AppDirectory=(Resolve-Path -LiteralPath $AppDirectory).Path
$service='ArchiveFsUncFilter'
$key="HKLM:\SYSTEM\CurrentControlSet\Services\$service"
# This altitude is for a disposable test machine only. A production INF
# must use an altitude allocated to this project by Microsoft.
$altitude='389999.47261'
if(Test-Path $key){throw 'The test requires a clean filter service'}
$filters=fltmc.exe filters | Out-String
if($LASTEXITCODE -or $filters.Contains($altitude)){throw 'The test altitude is already in use'}
$cert=$null
$registered=$false
$loaded=$false
$providerRegistered=$false
$providerKey='HKLM:\SYSTEM\CurrentControlSet\Services\ArchiveFSNamespaceTest'
$orderKey='HKLM:\SYSTEM\CurrentControlSet\Control\NetworkProvider\Order'
$oldOrder=(Get-ItemProperty -LiteralPath $orderKey -Name ProviderOrder).ProviderOrder
if(Test-Path $providerKey){throw 'The test requires an unused network provider name'}
try {
    $cert=New-SelfSignedCertificate -Type CodeSigningCert -Subject 'CN=ArchiveFS disposable kernel test' -CertStoreLocation Cert:\LocalMachine\My -KeyAlgorithm RSA -KeyLength 2048 -HashAlgorithm SHA256 -NotAfter (Get-Date).AddDays(1)
    $cer=Join-Path (Split-Path -Parent $Driver) 'ci-test.cer'
    Export-Certificate -Cert $cert -FilePath $cer|Out-Null
    Import-Certificate -FilePath $cer -CertStoreLocation Cert:\LocalMachine\Root|Out-Null
    Import-Certificate -FilePath $cer -CertStoreLocation Cert:\LocalMachine\TrustedPublisher|Out-Null
    $signtool=(Get-Command signtool.exe -ErrorAction Stop).Source
    & $signtool sign /v /fd SHA256 /sm /sha1 $cert.Thumbprint $Driver
    if($LASTEXITCODE){throw 'Test driver signing failed'}
    if((Get-AuthenticodeSignature $Driver).Status -ne 'Valid'){throw 'Embedded test signature is invalid'}
    $imagePath='\??\'+$Driver
    & sc.exe create $service 'type=' filesys 'start=' demand 'error=' normal 'binPath=' $imagePath 'group=' 'FSFilter Activity Monitor' 'depend=' FltMgr
    if($LASTEXITCODE){throw 'Cannot register the test minifilter'}
    $registered=$true
    $parameters=Join-Path $key 'Parameters'
    $instances=Join-Path $parameters 'Instances'
    $instance=Join-Path $instances $service
    New-Item $instance -Force|Out-Null
    New-ItemProperty $parameters -Name IncludeUnqualified -PropertyType DWord -Value 1 -Force|Out-Null
    New-ItemProperty $instances -Name DefaultInstance -PropertyType String -Value $service -Force|Out-Null
    New-ItemProperty $instance -Name Altitude -PropertyType String -Value $altitude -Force|Out-Null
    New-ItemProperty $instance -Name Flags -PropertyType DWord -Value 0 -Force|Out-Null
    & fltmc.exe load $service
    if($LASTEXITCODE){throw 'The test-signed kernel filter could not be loaded'}
    $loaded=$true
    & fltmc.exe instances -f $service
    if($LASTEXITCODE){throw 'Could not enumerate filter instances'}
    $dll=Join-Path (Split-Path -Parent $Driver) 'ArchiveFsNamespaceTest.dll'
    $source=Join-Path $PSScriptRoot '../../network-provider/provider.cpp'
    # This private network type is used only on the disposable test VM.
    & cl.exe /nologo /std:c++20 /EHsc /MT /utf-8 /LD /DARCHIVEFS_NETWORK_TYPE=0xF6A10000 $source "/Fe:$dll" /link
    if($LASTEXITCODE){throw 'Network provider build failed'}
    $providerRegistered=$true
    New-Item "$providerKey\NetworkProvider" -Force|Out-Null
    New-ItemProperty -LiteralPath $providerKey -Name Group -Value NetworkProvider -PropertyType String|Out-Null
    New-ItemProperty -LiteralPath "$providerKey\NetworkProvider" -Name Name -Value 'WinArchiveFSPro Namespace' -PropertyType String|Out-Null
    New-ItemProperty -LiteralPath "$providerKey\NetworkProvider" -Name ProviderPath -Value $dll -PropertyType ExpandString|Out-Null
    New-ItemProperty -LiteralPath "$providerKey\NetworkProvider" -Name Class -Value 1 -PropertyType DWord|Out-Null
    Set-ItemProperty -LiteralPath $orderKey -Name ProviderOrder -Value ('ArchiveFSNamespaceTest,'+$oldOrder)
    & python -u (Join-Path $PSScriptRoot 'windows_live.py') --app-directory $AppDirectory --require-unqualified --check-unload --network-provider
    if($LASTEXITCODE){throw 'Live UNC filter integration failed'}
    Write-Host 'PASS test-signed UNC filter live integration'
}finally{
    if($providerRegistered){
        Set-ItemProperty -LiteralPath $orderKey -Name ProviderOrder -Value $oldOrder
        Remove-Item -LiteralPath $providerKey -Recurse -Force -ErrorAction SilentlyContinue
    }
    if($loaded){& fltmc.exe unload $service}
    if($registered){& sc.exe delete $service}
    if($cert){
        foreach($store in @('Root','TrustedPublisher','My')){
            Remove-Item -LiteralPath "Cert:\LocalMachine\$store\$($cert.Thumbprint)" -Force -ErrorAction SilentlyContinue
        }
    }
}
