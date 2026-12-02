# SPDX-License-Identifier: GPL-3.0-only
[CmdletBinding()]
param([Parameter(Mandatory=$true)][ValidateSet('sccache','python')][string]$Program)
$ErrorActionPreference='Stop'
if($env:GITHUB_ACTIONS -ne 'true' -or $env:RUNNER_ENVIRONMENT -ne 'github-hosted'){
    Write-Host 'Loopback test rules are only configured on GitHub-hosted runners.'
    return
}
$exe=(Get-Command "$Program.exe" -CommandType Application -ErrorAction Stop|Select-Object -First 1).Source
if(!(Test-Path -LiteralPath $exe -PathType Leaf)){throw "Missing executable: $Program"}
$name="WinArchiveFSPro-CI-Loopback-$Program"
Get-NetFirewallRule -Name $name -ErrorAction SilentlyContinue|Remove-NetFirewallRule
New-NetFirewallRule -Name $name -DisplayName "WinArchiveFSPro CI $Program loopback" -Direction Inbound -Action Allow -Program $exe -Protocol TCP -Profile Any -LocalAddress '127.0.0.1','::1' -RemoteAddress '127.0.0.1','::1' | Out-Null
Write-Host "Configured local-only TCP access for $Program on the hosted runner."
