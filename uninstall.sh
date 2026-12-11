#!/bin/sh
# Generic Forx uninstaller: select a native uninstaller by OS and architecture.
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
PLATFORM=$(sh "$ROOT/scripts/detect-platform.sh") || exit 1

case "$PLATFORM" in
  linux_x86_64)
    exec sh "$ROOT/installers/linux_x86_64/uninstall.sh" "$@"
    ;;
  windows_x86_64)
    if command -v pwsh.exe >/dev/null 2>&1; then
      POWERSHELL=pwsh.exe
    elif command -v powershell.exe >/dev/null 2>&1; then
      POWERSHELL=powershell.exe
    else
      echo "No support, sorry. Run uninstall.ps1 from native Windows PowerShell; Forx has no Windows installation to remove yet." >&2
      exit 1
    fi
    exec "$POWERSHELL" -NoProfile -ExecutionPolicy Bypass -File "$ROOT/installers/windows_x86_64/uninstall.ps1" "$@"
    ;;
  *)
    echo "No support, sorry: $PLATFORM." >&2
    exit 1
    ;;
esac
