#!/bin/sh
# Print the canonical target key used by the platform-specific installers.
# FORX_TEST_UNAME_S / FORX_TEST_UNAME_M are test-only overrides for CI.
set -eu

OS_NAME=${FORX_TEST_UNAME_S:-$(uname -s)}
ARCH_NAME=${FORX_TEST_UNAME_M:-$(uname -m)}

case "$OS_NAME:$ARCH_NAME" in
  Linux:x86_64|Linux:amd64)
    printf '%s\n' linux_x86_64
    ;;
  MINGW*:x86_64|MSYS*:x86_64|CYGWIN*:x86_64|Windows_NT:AMD64|Windows_NT:x86_64)
    printf '%s\n' windows_x86_64
    ;;
  *)
    echo "No support, sorry. Detected $OS_NAME/$ARCH_NAME; available targets: Linux x86_64." >&2
    exit 1
    ;;
esac
