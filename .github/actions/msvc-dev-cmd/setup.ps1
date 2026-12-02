param(
    [Parameter(Mandatory=$true)]
    [ValidateSet('x64','x86','arm64','x64_arm64')]
    [string]$Architecture
)
$ErrorActionPreference='Stop'

$requested=$Architecture.ToLowerInvariant()
switch($requested){
    'x64' {$target='x64';$hostArch='x64'}
    'x86' {$target='x86';$hostArch='x64'}
    'arm64' {$target='arm64';$hostArch='x64'}
    'x64_arm64' {$target='arm64';$hostArch='x64'}
}

$vswhere=Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Microsoft Visual Studio\Installer\vswhere.exe'
if(!(Test-Path -LiteralPath $vswhere)){throw 'Visual Studio Installer vswhere.exe was not found'}
$install=(& $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | Select-Object -First 1)
if(!$install){throw 'No Visual Studio installation with C++ tools was found'}
$vsdevcmd=Join-Path $install 'Common7\Tools\VsDevCmd.bat'
if(!(Test-Path -LiteralPath $vsdevcmd)){throw ('VsDevCmd.bat was not found under '+$install)}

$before=@{}
Get-ChildItem Env: | ForEach-Object {$before[$_.Name]=$_.Value}
$cmd=Join-Path $env:RUNNER_TEMP ('archivefs-vsdevcmd-'+[guid]::NewGuid().ToString('N')+'.cmd')
try{
    @(
        '@echo off',
        ('call "'+$vsdevcmd+'" -no_logo -arch='+$target+' -host_arch='+$hostArch),
        'if errorlevel 1 exit /b %errorlevel%',
        'set'
    ) | Set-Content -LiteralPath $cmd -Encoding ascii
    $environment=@(& $env:ComSpec /d /c $cmd)
    if($LASTEXITCODE){throw ('VsDevCmd failed with exit code '+$LASTEXITCODE)}
}finally{
    Remove-Item -LiteralPath $cmd -Force -ErrorAction SilentlyContinue
}

foreach($line in $environment){
    $index=$line.IndexOf('=')
    if($index -le 0){continue}
    $name=$line.Substring(0,$index)
    if($name.StartsWith('=')){continue}
    $value=$line.Substring($index+1)
    if($before.ContainsKey($name) -and $before[$name] -eq $value){continue}
    Set-Item -Path ('Env:'+$name) -Value $value
    $delimiter='ARCHIVEFS_ENV_'+[guid]::NewGuid().ToString('N')
    Add-Content -LiteralPath $env:GITHUB_ENV -Encoding utf8 -Value ($name+'<<'+$delimiter)
    Add-Content -LiteralPath $env:GITHUB_ENV -Encoding utf8 -Value $value
    Add-Content -LiteralPath $env:GITHUB_ENV -Encoding utf8 -Value $delimiter
}

if($env:VSCMD_ARG_TGT_ARCH -ne $target){
    throw ('Visual Studio selected target '+$env:VSCMD_ARG_TGT_ARCH+', expected '+$target)
}
$cl=(Get-Command cl.exe -ErrorAction Stop).Source
$pattern='\\bin\\Host[^\\]+\\'+[regex]::Escape($target)+'\\cl\.exe$'
if($cl -notmatch $pattern){throw ('Unexpected compiler path for '+$target+': '+$cl)}
Write-Host ('MSVC target '+$target+' initialized from '+$cl)
