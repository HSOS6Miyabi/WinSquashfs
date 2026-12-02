# SPDX-License-Identifier: GPL-3.0-only
$ErrorActionPreference = 'Stop'
$version = '3.13'
$sha256 = 'DB9A1038BBC0E53FEF24F423FD609979BD578E942F1BE1198DB186D1C42652A3'
$programFiles = [Environment]::GetEnvironmentVariable('ProgramFiles(x86)')
if (!$programFiles) { $programFiles = $env:ProgramFiles }
$compiler = Join-Path $programFiles 'NSIS\makensis.exe'

function Test-Compiler {
    if (!(Test-Path -LiteralPath $compiler -PathType Leaf)) { return $false }
    $actual = (& $compiler /VERSION | Out-String).Trim()
    return ($LASTEXITCODE -eq 0 -and $actual -eq "v$version")
}
if (Test-Compiler) { return $compiler }

$dir = Join-Path (Split-Path -Parent $PSScriptRoot) 'artifacts/nsis'
New-Item -ItemType Directory -Force $dir | Out-Null
$installer = Join-Path $dir "nsis-$version-setup.exe"
function Test-InstallerHash([string]$Path) {
    (Test-Path -LiteralPath $Path -PathType Leaf) -and
        ((Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash -eq $sha256)
}
if (!(Test-InstallerHash $installer)) {
    $urls = @(
        "https://downloads.sourceforge.net/project/nsis/NSIS%203/$version/nsis-$version-setup.exe",
        "https://master.dl.sourceforge.net/project/nsis/NSIS%203/$version/nsis-$version-setup.exe",
        "https://sourceforge.net/projects/nsis/files/NSIS%203/$version/nsis-$version-setup.exe/download"
    )
    $partial = "$installer.download"
    Remove-Item -LiteralPath $installer -Force -ErrorAction SilentlyContinue
    foreach ($url in $urls) {
        for ($attempt = 1; $attempt -le 3; $attempt++) {
            try {
                Invoke-WebRequest -Uri $url -OutFile $partial -UseBasicParsing -TimeoutSec 60
                if (!(Test-InstallerHash $partial)) { throw 'NSIS installer SHA-256 mismatch' }
                Move-Item -LiteralPath $partial -Destination $installer -Force
                break
            } catch {
                Remove-Item -LiteralPath $partial -Force -ErrorAction SilentlyContinue
                Write-Warning "NSIS download attempt $attempt failed: $($_.Exception.Message)"
                if ($attempt -lt 3) { Start-Sleep -Seconds (2 * $attempt) }
            }
        }
        if (Test-InstallerHash $installer) { break }
    }
}
if (!(Test-InstallerHash $installer)) { throw 'Unable to obtain the verified NSIS installer' }
$p = Start-Process -FilePath $installer -ArgumentList '/S' -Wait -PassThru
if ($p.ExitCode -ne 0) { throw "NSIS installer exited with $($p.ExitCode)" }
if (!(Test-Compiler)) { throw "NSIS $version compiler is unavailable after installation" }
return $compiler
