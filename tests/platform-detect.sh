#!/bin/sh
# Verify canonical platform detection without depending on the runner OS.
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
DETECT="$ROOT/scripts/detect-platform.sh"

linux=$(FORX_TEST_UNAME_S=Linux FORX_TEST_UNAME_M=x86_64 sh "$DETECT")
[ "$linux" = "linux_x86_64" ]

windows=$(FORX_TEST_UNAME_S=MINGW64_NT-10.0-22631 FORX_TEST_UNAME_M=x86_64 sh "$DETECT")
[ "$windows" = "windows_x86_64" ]

if FORX_TEST_UNAME_S=Darwin FORX_TEST_UNAME_M=arm64 sh "$DETECT" > /dev/null 2>&1; then
  echo "Unsupported Darwin/arm64 platform was accepted." >&2
  exit 1
fi

if FORX_TEST_UNAME_S=Linux FORX_TEST_UNAME_M=aarch64 sh "$DETECT" > /dev/null 2>&1; then
  echo "Unsupported Linux/aarch64 platform was accepted." >&2
  exit 1
fi

echo "platform detection: passed"
