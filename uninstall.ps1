$ErrorActionPreference = "Stop"
if ($env:OS -ne "Windows_NT") {
    Write-Error "uninstall.ps1 must be run on Windows."
    exit 1
}
$architecture = $env:PROCESSOR_ARCHITEW6432
if (-not $architecture) { $architecture = $env:PROCESSOR_ARCHITECTURE }
if ($architecture -notin @("AMD64", "x86_64")) {
    Write-Error "Forx supports Windows x86-64 only. Detected: $architecture"
    exit 1
}
$uninstaller = Join-Path $PSScriptRoot "installers\windows_x86_64\uninstall.ps1"
& powershell.exe -NoLogo -NoProfile -ExecutionPolicy Bypass -File $uninstaller @args
exit $LASTEXITCODE
