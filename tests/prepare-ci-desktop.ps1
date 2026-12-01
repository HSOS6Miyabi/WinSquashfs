# SPDX-License-Identifier: GPL-3.0-only
# Only prepare disposable GitHub-hosted desktop test machines.
$ErrorActionPreference='Stop'
if($env:GITHUB_ACTIONS -ne 'true' -or $env:RUNNER_ENVIRONMENT -ne 'github-hosted'){return}
if([Environment]::OSVersion.Version.Build -lt 22000){return}
# The documented OOBE policy suppresses the first-sign-in privacy wizard.
# Do not accept privacy choices or configure the user's real installation.
foreach($key in @('HKLM:\SOFTWARE\Policies\Microsoft\Windows\OOBE','HKCU:\SOFTWARE\Policies\Microsoft\Windows\OOBE')){
    New-Item -Path $key -Force|Out-Null
    New-ItemProperty -Path $key -Name DisablePrivacyExperience -Value 1 -PropertyType DWord -Force|Out-Null
}
$session=(Get-Process -Id $PID).SessionId
function Get-OnboardingProcess {
    Get-Process -Name CloudExperienceHost,CloudExperienceHostBroker,UserOOBEBroker,WWAHost -ErrorAction SilentlyContinue |
        Where-Object {$_.SessionId -eq $session -and
            ($_.ProcessName -ne 'WWAHost' -or $_.MainWindowTitle -eq 'Microsoft account')}
}
$deadline=[DateTime]::UtcNow.AddSeconds(15)
do {
    $onboarding=@(Get-OnboardingProcess)
    if(!$onboarding.Count){break}
    foreach($process in $onboarding){
        Write-Host "Closing test desktop onboarding: $($process.ProcessName) ($($process.Id))"
        try{Stop-Process -Id $process.Id -Force -ErrorAction Stop}catch{if(!$process.HasExited){throw}}
    }
    Start-Sleep -Milliseconds 500
}while([DateTime]::UtcNow -lt $deadline)
if(@(Get-OnboardingProcess).Count){throw 'Windows onboarding is still active in the test desktop'}
Write-Host 'Prepared GitHub-hosted Windows desktop for interactive testing'
