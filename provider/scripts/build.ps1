<#
.SYNOPSIS
    Builds the credential provider DLL.

.DESCRIPTION
    Locates Visual Studio with vswhere, sets up the native build environment for the
    target architecture, and runs MSBuild. No need to open the IDE or launch a
    Developer Command Prompt.
#>

[CmdletBinding()]
param(
    [ValidateSet('Release', 'Debug')]
    [string]$Configuration = 'Release',

    # Defaults to whatever LogonUI.exe is built for, since that is the process that has
    # to load the result. Read from its PE header rather than asked of the environment:
    # PROCESSOR_ARCHITECTURE describes the current process, and .NET's OSArchitecture has
    # been seen reporting x64 on this ARM64 machine depending on which shell is running.
    [ValidateSet('ARM64', 'x64')]
    [string]$Platform = $(
        $bytes = [IO.File]::ReadAllBytes("$env:SystemRoot\System32\LogonUI.exe")
        $peOffset = [BitConverter]::ToInt32($bytes, 0x3C)
        switch ([BitConverter]::ToUInt16($bytes, $peOffset + 4)) {
            0xAA64  { 'ARM64' }
            default { 'x64' }
        }
    )
)

$ErrorActionPreference = 'Stop'

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path $vswhere)) {
    throw "vswhere not found. Install Visual Studio with the C++ desktop workload."
}

# -latest and -products * so this finds Community, Professional or Build Tools, and
$vsPath = & $vswhere -latest -products * -property installationPath
if (-not $vsPath) {
    throw "No Visual Studio installation found with vswhere."
}

$vcvars = Join-Path $vsPath 'VC\Auxiliary\Build\vcvarsall.bat'
if (-not (Test-Path $vcvars)) {
    throw "vcvarsall.bat not found under $vsPath - the C++ workload may not be installed."
}

$projectDir = Split-Path $PSScriptRoot -Parent
$project = Join-Path $projectDir 'QrCredentialProvider.vcxproj'

Write-Host "Building $Configuration|$Platform" -ForegroundColor Cyan
Write-Host "  using $vsPath"

# vcvarsall must run in the same shell as msbuild, hence the single cmd invocation.
# The architecture argument is host_target; on ARM64 both are arm64.
$arch = if ($Platform -eq 'ARM64') { 'arm64' } else { 'x64' }

$command = "call `"$vcvars`" $arch >nul 2>&1 && msbuild `"$project`" " +
           "/p:Configuration=$Configuration /p:Platform=$Platform /v:minimal /nologo"

cmd /c $command
if ($LASTEXITCODE -ne 0) {
    throw "Build failed with exit code $LASTEXITCODE"
}

$outDir = Join-Path $projectDir "build\$Platform\$Configuration"
$dll = Join-Path $outDir 'QrCredentialProvider.dll'

Write-Host ""
Write-Host "Built: $dll" -ForegroundColor Green
Write-Host ""
# install.ps1 derives the same default this did, so the flag is only worth repeating
# when it was passed explicitly - otherwise it looks required when it isn't.
$installArgs = if ($PSBoundParameters.ContainsKey('Platform')) { " -Platform $Platform" } else { '' }

Write-Host "Install with, as Administrator:" -ForegroundColor Cyan
Write-Host "  provider\scripts\install.ps1$installArgs"