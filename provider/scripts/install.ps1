<#
.SYNOPSIS
    Installs the QR Unlock credential provider.

.DESCRIPTION
    Copies the built DLL to a local install directory and creates the two registry
    entries Windows needs to discover a credential provider:

      1. HKLM\SOFTWARE\Classes\CLSID\{CLSID}\InprocServer32
         Standard COM registration - tells Windows which DLL implements the class.

      2. HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\Authentication\Credential Providers\{CLSID}
         Tells LogonUI to actually load it on the logon/unlock screen.

    Must be run as Administrator.

.NOTES
    Take a VM snapshot first. A faulty credential provider can make a machine
    impossible to sign into.
#>

[CmdletBinding()]
param(
    [ValidateSet('Release', 'Debug')]
    [string]$Configuration = 'Release',

    # Same default as build.ps1: whatever LogonUI.exe itself is built for, since it is the
    # process that has to load the DLL. Read from its PE header - see build.ps1 for why
    # the environment is not trusted for this.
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

# Must match Guid.h.
$CLSID = '{EFB5AA5C-34D7-4B92-B141-E0BD4B2E7D6A}'
$FriendlyName = 'QR Unlock Credential Provider'
$InstallDir = Join-Path $env:ProgramFiles 'QrUnlock'

# --- checks -------------------------------------------------------------------------

$isAdmin = ([Security.Principal.WindowsPrincipal] `
    [Security.Principal.WindowsIdentity]::GetCurrent()
).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)

if (-not $isAdmin) {
    throw "Must be run as Administrator. Right-click PowerShell -> Run as administrator."
}

$projectRoot = Split-Path $PSScriptRoot -Parent
$source = Join-Path $projectRoot "build\$Platform\$Configuration\QrCredentialProvider.dll"

if (-not (Test-Path $source)) {
    throw "DLL not found at $source. Build it first: provider\scripts\build.ps1"
}

# A mismatched DLL produces no error anywhere - the tile just never appears - so check
# up front. Compared against LogonUI.exe itself, not $env:PROCESSOR_ARCHITECTURE, which
# reports the current process and is wrong under x64 emulation.
function Get-PeMachine([string]$path) {
    $bytes = [IO.File]::ReadAllBytes($path)
    $peOffset = [BitConverter]::ToInt32($bytes, 0x3C)
    $machine = [BitConverter]::ToUInt16($bytes, $peOffset + 4)

    switch ($machine) {
        0xAA64  { 'ARM64' }
        0x8664  { 'x64' }
        0x014C  { 'x86' }
        default { "0x{0:X}" -f $machine }
    }
}

$dllArch = Get-PeMachine $source
$logonUiArch = Get-PeMachine "$env:SystemRoot\System32\LogonUI.exe"

if ($dllArch -ne $logonUiArch) {
    Write-Warning "DLL is $dllArch but LogonUI.exe is $logonUiArch."
    Write-Warning "LogonUI cannot load a mismatched credential provider - the tile will never appear."
    Write-Warning "Rebuild with:  build.ps1 -Platform $logonUiArch"
} else {
    Write-Host "  arch     -> $dllArch (matches LogonUI.exe)" -ForegroundColor DarkGray
}

# --- install ------------------------------------------------------------------------

Write-Host "Installing $FriendlyName ($dllArch $Configuration)" -ForegroundColor Cyan

New-Item -ItemType Directory -Force -Path $InstallDir | Out-Null
$target = Join-Path $InstallDir 'QrCredentialProvider.dll'

# Fails if LogonUI currently has the DLL loaded. Dismissing the lock screen releases it.
try {
    Copy-Item $source $target
} catch {
    throw "Could not copy the DLL (is it loaded by LogonUI?). Dismiss the lock screen and retry.`n$_"
}

Write-Host "  DLL      -> $target"

# COM registration.
$clsidKey = "HKLM:\SOFTWARE\Classes\CLSID\$CLSID"
New-Item -Path $clsidKey -Force | Out-Null
Set-ItemProperty -Path $clsidKey -Name '(Default)' -Value $FriendlyName

$inprocKey = "$clsidKey\InprocServer32"
New-Item -Path $inprocKey -Force | Out-Null
Set-ItemProperty -Path $inprocKey -Name '(Default)' -Value $target

# Apartment is what credential providers use; LogonUI's UI thread is an STA.
Set-ItemProperty -Path $inprocKey -Name 'ThreadingModel' -Value 'Apartment'

Write-Host "  COM      -> $clsidKey"

# This is the key that puts the tile on the lock screen, and the only one that can
# affect your ability to sign in.
$cpKey = "HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Authentication\Credential Providers\$CLSID"

New-Item -Path $cpKey -Force | Out-Null
Set-ItemProperty -Path $cpKey -Name '(Default)' -Value $FriendlyName

Write-Host "  Provider -> $cpKey"

Write-Host ""
Write-Host "Installed." -ForegroundColor Green
Write-Host ""
Write-Host "Next: Start the agent:  npm run demo" -ForegroundColor Cyan
Write-Host ""
Write-Host "Log file: C:\ProgramData\QrUnlock\provider.log"
Write-Host "  (LogonUI has no console - this log is how you debug the provider)"
