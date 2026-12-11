$ErrorActionPreference = "Stop"
if ($env:OS -ne "Windows_NT") {
    Write-Error "uninstall.ps1 must be run on Windows."
    exit 1
}
if ($env:PROCESSOR_ARCHITECTURE -notin @("AMD64", "x86_64")) {
    Write-Host "No support, sorry. Windows architecture is unsupported." -ForegroundColor Red
    exit 1
}
& "$PSScriptRoot/installers/windows_x86_64/uninstall.ps1" @args
exit 1
