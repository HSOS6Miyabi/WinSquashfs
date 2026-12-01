param([ValidateSet('x64','x86','arm64')][string]$Architecture='x64')
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$dir = Join-Path $root 'artifacts'
New-Item -ItemType Directory -Force $dir | Out-Null
$msi = Join-Path $dir 'winfsp.msi'
$versions=([xml](Get-Content (Join-Path $root 'Directory.Build.props') -Raw)).Project.PropertyGroup
$url="https://github.com/winfsp/winfsp/releases/download/$($versions.WinFspRelease)/winfsp-$($versions.WinFspRuntimeVersion).msi"
function Test-InstallerHash([string]$Path) {
    (Test-Path -LiteralPath $Path -PathType Leaf) -and ((Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash -eq $versions.WinFspMsiSha256)
}
if (!(Test-InstallerHash $msi)) {
    Remove-Item -LiteralPath $msi -Force -ErrorAction SilentlyContinue
    $partial="$msi.download"
    for ($attempt=1; $attempt -le 4; $attempt++) {
        try {
            # A unique query avoids stale, expired signed GitHub asset redirects.
            $fresh="$url`?download=1&nonce=$([guid]::NewGuid().ToString('N'))"
            Invoke-WebRequest $fresh -OutFile $partial -UseBasicParsing -TimeoutSec 60
            if (!(Test-InstallerHash $partial)) { throw 'WinFsp installer hash mismatch' }
            Move-Item -LiteralPath $partial -Destination $msi -Force
            break
        } catch {
            Remove-Item -LiteralPath $partial -Force -ErrorAction SilentlyContinue
            if ($attempt -eq 4) { throw }
            Write-Warning "WinFsp download attempt $attempt failed; retrying: $($_.Exception.Message)"
            Start-Sleep -Seconds (2*$attempt)
        }
    }
}
if (!(Test-InstallerHash $msi)) { throw 'Missing or invalid WinFsp installer' }
$p = Start-Process msiexec.exe -ArgumentList @('/i',('"' + $msi + '"'),'/qn','/norestart','ADDLOCAL=ALL') -Wait -PassThru
if ($p.ExitCode -notin 0,3010) { throw "WinFsp install returned $($p.ExitCode)" }
$machine=[Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::LocalMachine,[Microsoft.Win32.RegistryView]::Registry32)
try {
    $key=$machine.OpenSubKey('SOFTWARE\WinFsp')
    if(!$key){throw 'WinFsp installation is not registered'}
    try {$installDir=$key.GetValue('InstallDir')}finally{$key.Dispose()}
} finally {$machine.Dispose()}
$arch=if($Architecture -eq 'arm64'){'a64'}else{$Architecture}
$dll=Join-Path $installDir "bin\winfsp-$arch.dll"
$info=[Diagnostics.FileVersionInfo]::GetVersionInfo($dll)
$installed=[version]::new($info.FileMajorPart,$info.FileMinorPart,$info.FileBuildPart,$info.FilePrivatePart)
$required=[version]($versions.WinFspRuntimeVersion + '.0')
if($installed.Major -ne $required.Major -or $installed -lt $required){throw "WinFsp $installed is incompatible; required $required"}
Write-Host "WinFsp runtime: $installed at $dll"

