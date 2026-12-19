[CmdletBinding()]
param([string]$InstallPath = "")

$ErrorActionPreference = "Stop"
if ($env:OS -ne "Windows_NT") { throw "The Forx Windows uninstaller must be run on Windows." }
if ([string]::IsNullOrWhiteSpace($InstallPath)) {
    if (-not $env:LOCALAPPDATA) { throw "LOCALAPPDATA is not defined." }
    $InstallPath = Join-Path $env:LOCALAPPDATA "Programs\Forx"
}

$InstallPath = [Environment]::ExpandEnvironmentVariables($InstallPath)
$InstallPath = [IO.Path]::GetFullPath($InstallPath)
$normalizedInstallPath = $InstallPath.TrimEnd('\')
if (Test-Path -LiteralPath $InstallPath) {
    Remove-Item -LiteralPath $InstallPath -Recurse -Force
}

$userPath = [Environment]::GetEnvironmentVariable("Path", "User")
if (-not [string]::IsNullOrWhiteSpace($userPath)) {
    $remainingEntries = @($userPath -split ';' | Where-Object {
        $_.Trim() -and $_.Trim().TrimEnd('\') -ine $normalizedInstallPath
    })
    [Environment]::SetEnvironmentVariable("Path", ($remainingEntries -join ';'), "User")
}
$env:Path = (($env:Path -split ';' | Where-Object {
    $_.Trim() -and $_.Trim().TrimEnd('\') -ine $normalizedInstallPath
}) -join ';')

Write-Host "Forx was uninstalled from: $InstallPath" -ForegroundColor Green
Write-Host "User projects and Forx library/configuration data were not removed."
