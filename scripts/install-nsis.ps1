# SPDX-License-Identifier: GPL-3.0-only
$ErrorActionPreference = 'Stop'
$version = '3.13'
$sha256 = 'DB9A1038BBC0E53FEF24F423FD609979BD578E942F1BE1198DB186D1C42652A3'
$programFiles = [Environment]::GetEnvironmentVariable('ProgramFiles(x86)')
if (!$programFiles) { $programFiles = $env:ProgramFiles }
$compiler = Join-Path $programFiles 'NSIS\makensis.exe'
$dir = Join-Path (Split-Path -Parent $PSScriptRoot) 'artifacts/nsis'
$installer = Join-Path $dir "nsis-$version-setup.exe"

function Test-Compiler {
    if (!(Test-Path -LiteralPath $compiler -PathType Leaf)) { return $false }
    $actual = (& $compiler /VERSION | Out-String).Trim()
    return ($LASTEXITCODE -eq 0 -and $actual -in @($version, "v$version"))
}
function Test-InstallerHash([string]$Path) {
    (Test-Path -LiteralPath $Path -PathType Leaf) -and
        ((Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash -eq $sha256)
}
function Save-VerifiedInstaller([string]$Source) {
    if (!(Test-InstallerHash $Source)) {
        $actual = (Get-FileHash -LiteralPath $Source -Algorithm SHA256).Hash
        throw "Unexpected NSIS SHA-256: $actual"
    }
    Move-Item -LiteralPath $Source -Destination $installer -Force
}

if (Test-Compiler) { return $compiler }
New-Item -ItemType Directory -Force $dir | Out-Null
if (!(Test-InstallerHash $installer)) {
    Remove-Item -LiteralPath $installer -Force -ErrorAction SilentlyContinue
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    # The approved Chocolatey package contains the original upstream installer.
    # Extract and verify the executable before running it; no package scripts run.
    $sources = @(
        @{ Uri = "https://community.chocolatey.org/api/v2/package/nsis.install/$version.0"; Package = $true },
        @{ Uri = "https://packages.chocolatey.org/nsis.install.$version.0.nupkg"; Package = $true },
        @{ Uri = "https://downloads.sourceforge.net/project/nsis/NSIS%203/$version/nsis-$version-setup.exe"; Package = $false },
        @{ Uri = "https://sourceforge.net/projects/nsis/files/NSIS%203/$version/nsis-$version-setup.exe/download"; Package = $false }
    )
    $download = Join-Path $dir 'nsis.download'
    $partial = Join-Path $dir 'nsis.exe.partial'
    foreach ($source in $sources) {
        for ($attempt = 1; $attempt -le 3; $attempt++) {
            try {
                Invoke-WebRequest -Uri $source.Uri -OutFile $download -UseBasicParsing -TimeoutSec 60
                if ($source.Package) {
                    $archive = [IO.Compression.ZipFile]::OpenRead($download)
                    try {
                        $entry = $archive.GetEntry("tools/nsis-$version-setup.exe")
                        if (!$entry) { throw 'NSIS installer is missing from the package' }
                        [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $partial, $true)
                    } finally { $archive.Dispose() }
                } else {
                    Move-Item -LiteralPath $download -Destination $partial -Force
                }
                Save-VerifiedInstaller $partial
                Write-Host "Verified NSIS installer from $($source.Uri)"
                break
            } catch {
                Write-Warning "NSIS download $($source.Uri), attempt $attempt failed: $($_.Exception.Message)"
                if ($attempt -lt 3) { Start-Sleep -Seconds (2 * $attempt) }
            } finally {
                Remove-Item -LiteralPath $download,$partial -Force -ErrorAction SilentlyContinue
            }
        }
        if (Test-InstallerHash $installer) { break }
    }
}
if (!(Test-InstallerHash $installer)) {
    # NuGet also supports retrieving a package through the versioned v2 feed,
    # independently of the direct package download endpoint.
    $packages = Join-Path $dir 'packages'
    for ($attempt = 1; $attempt -le 3; $attempt++) {
        try {
            & nuget.exe install nsis.install -Version "$version.0" -Source 'https://community.chocolatey.org/api/v2/' -OutputDirectory $packages -ExcludeVersion -NonInteractive -DirectDownload | Out-Host
            if ($LASTEXITCODE -ne 0) { throw "NuGet exited with $LASTEXITCODE" }
            Save-VerifiedInstaller (Join-Path $packages "nsis.install/tools/nsis-$version-setup.exe")
            break
        } catch {
            Write-Warning "NSIS package retrieval attempt $attempt failed: $($_.Exception.Message)"
            if ($attempt -lt 3) { Start-Sleep -Seconds (3 * $attempt) }
        } finally {
            Remove-Item -LiteralPath $packages -Recurse -Force -ErrorAction SilentlyContinue
        }
    }
}
if (!(Test-InstallerHash $installer)) { throw 'Unable to obtain the verified NSIS installer' }
$p = Start-Process -FilePath $installer -ArgumentList '/S' -Wait -PassThru
if ($p.ExitCode -ne 0) { throw "NSIS installer exited with $($p.ExitCode)" }
if (!(Test-Compiler)) { throw "NSIS $version compiler is unavailable after installation" }
return $compiler
