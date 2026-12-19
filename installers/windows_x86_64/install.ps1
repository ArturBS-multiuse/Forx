[CmdletBinding()]
param([string]$InstallPath = "")

$ErrorActionPreference = "Stop"
if ($env:OS -ne "Windows_NT") { throw "The Forx Windows installer must be run on Windows." }

$architecture = $env:PROCESSOR_ARCHITEW6432
if (-not $architecture) { $architecture = $env:PROCESSOR_ARCHITECTURE }
if ($architecture -notin @("AMD64", "x86_64")) {
    throw "Forx supports Windows x86-64 only. Detected: $architecture"
}
if ([string]::IsNullOrWhiteSpace($InstallPath)) {
    if (-not $env:LOCALAPPDATA) { throw "LOCALAPPDATA is not defined." }
    $InstallPath = Join-Path $env:LOCALAPPDATA "Programs\Forx"
}

$repositoryRoot = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
$sourceDirectory = Join-Path $repositoryRoot "bin\windows_x86_64"
$requiredFiles = @(
    "forx.exe",
    "libforx_gc_runtime.a",
    "libforx_fs_runtime.a",
    "libforx_container_runtime.a",
    "libforx_net_runtime.a",
    "libforx_windows_compat.a"
)
$missingFiles = @($requiredFiles | Where-Object {
    -not (Test-Path -LiteralPath (Join-Path $sourceDirectory $_) -PathType Leaf)
})
if ($missingFiles.Count -gt 0) {
    throw ("Windows release files are missing: " + ($missingFiles -join ", ") +
        ". Build or download the Windows x86-64 release before installing.")
}

$InstallPath = [Environment]::ExpandEnvironmentVariables($InstallPath)
$InstallPath = [IO.Path]::GetFullPath($InstallPath)
New-Item -ItemType Directory -Path $InstallPath -Force | Out-Null
foreach ($file in $requiredFiles) {
    Copy-Item -LiteralPath (Join-Path $sourceDirectory $file) -Destination (Join-Path $InstallPath $file) -Force
}

$compiler = Join-Path $InstallPath "forx.exe"
& $compiler --version
if ($LASTEXITCODE -ne 0) { throw "The installed Forx compiler failed its version check." }

$normalizedInstallPath = $InstallPath.TrimEnd('\')
$userPath = [Environment]::GetEnvironmentVariable("Path", "User")
$pathEntries = @($userPath -split ';' | Where-Object { $_.Trim() })
$alreadyPresent = $false
foreach ($entry in $pathEntries) {
    if ($entry.TrimEnd('\') -ieq $normalizedInstallPath) { $alreadyPresent = $true; break }
}
if (-not $alreadyPresent) {
    $newUserPath = if ([string]::IsNullOrWhiteSpace($userPath)) {
        $normalizedInstallPath
    } else {
        $userPath.TrimEnd(';') + ";" + $normalizedInstallPath
    }
    [Environment]::SetEnvironmentVariable("Path", $newUserPath, "User")
}
if (($env:Path -split ';' | Where-Object { $_.TrimEnd('\') -ieq $normalizedInstallPath }).Count -eq 0) {
    $env:Path = $normalizedInstallPath + ";" + $env:Path
}

Write-Host "Forx was installed to: $InstallPath" -ForegroundColor Green
Write-Host "Open a new terminal to use 'forx' from PATH."
