# SPDX-License-Identifier: GPL-3.0-only
$ErrorActionPreference = 'Stop'
$nsis = & "$PSScriptRoot/install-nsis.ps1"
if (!(Test-Path -LiteralPath $nsis -PathType Leaf)) { throw 'NSIS compiler path is invalid' }
$work = Join-Path $env:RUNNER_TEMP ("archivefs-nsis-" + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $work | Out-Null
try {
    $source = Join-Path $work 'test.nsi'
    @'
Unicode true
ManifestDPIAware true
ManifestDPIAwareness "PerMonitorV2,System"
!include "MUI2.nsh"
!include "LogicLib.nsh"
!include "FileFunc.nsh"
!include "WordFunc.nsh"
!include "nsDialogs.nsh"
Name "NSIS compiler test"
OutFile "test.exe"
RequestExecutionLevel user
SilentInstall silent
Section
    SetOutPath "$TEMP"
SectionEnd
'@ | Set-Content -LiteralPath $source -Encoding utf8
    & $nsis /V2 $source
    if ($LASTEXITCODE -ne 0) { throw "NSIS compilation failed: $LASTEXITCODE" }
    $setup = Join-Path $work 'test.exe'
    if (!(Test-Path -LiteralPath $setup -PathType Leaf)) { throw 'NSIS did not generate an executable' }
    $p = Start-Process -FilePath $setup -ArgumentList '/S' -Wait -PassThru
    if ($p.ExitCode -ne 0) { throw "NSIS test installer failed: $($p.ExitCode)" }
    Write-Host 'PASS NSIS compiler, required headers and generated installer'
} finally {
    # Antivirus scanning and installer shutdown can retain temporary handles.
    for ($attempt = 0; $attempt -lt 20; $attempt++) {
        if (!(Test-Path -LiteralPath $work)) { break }
        try {
            Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction Stop
            break
        } catch {
            if ($attempt -eq 19) {
                Write-Warning "Temporary NSIS test files remain in RUNNER_TEMP: $($_.Exception.Message)"
            } else {
                Start-Sleep -Milliseconds 500
            }
        }
    }
}
