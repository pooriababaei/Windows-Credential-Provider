<#
.SYNOPSIS
    Removes the QR Unlock credential provider.

.DESCRIPTION
    Deletes both registry registrations and the installed DLL, returning the logon
    screen to stock behaviour.
#>

[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'

# Must match Guid.h.
$CLSID = '{EFB5AA5C-34D7-4B92-B141-E0BD4B2E7D6A}'
$InstallDir = Join-Path $env:ProgramFiles 'QrUnlock'

$isAdmin = ([Security.Principal.WindowsPrincipal] `
    [Security.Principal.WindowsIdentity]::GetCurrent()
).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)

if (-not $isAdmin) {
    throw "Must be run as Administrator."
}

Write-Host "Removing QR Unlock credential provider" -ForegroundColor Cyan

# Order matters: unregister from LogonUI first, so that even if a later step fails the
# provider is already out of the logon path.
$cpKey = "HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Authentication\Credential Providers\$CLSID"
if (Test-Path $cpKey) {
    Remove-Item $cpKey -Recurse -Force
    Write-Host "  removed provider registration"
} else {
    Write-Host "  provider registration not present"
}

$clsidKey = "HKLM:\SOFTWARE\Classes\CLSID\$CLSID"
if (Test-Path $clsidKey) {
    Remove-Item $clsidKey -Recurse -Force
    Write-Host "  removed COM registration"
} else {
    Write-Host "  COM registration not present"
}

$dll = Join-Path $InstallDir 'QrCredentialProvider.dll'
if (Test-Path $dll) {
    try {
        Remove-Item $dll -Force
        Write-Host "  removed $dll"
    } catch {
        # Held open by LogonUI. Harmless - it is already unregistered, so it will not be
        # loaded again, and the file can be deleted after a reboot.
        Write-Warning "Could not delete the DLL (likely still loaded). It is unregistered; delete after a reboot."
    }

    if ((Get-ChildItem $InstallDir -Force -ErrorAction SilentlyContinue | Measure-Object).Count -eq 0) {
        Remove-Item $InstallDir -Force -ErrorAction SilentlyContinue
    }
}

Write-Host ""
Write-Host "Removed. The logon screen is back to normal." -ForegroundColor Green
