#!/bin/sh
# Verify that the compiler can compile the GC runtime from the relocated source tree.
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
FORX="$ROOT/bin/linux_x86_64/forx"
RUNTIME="$ROOT/bin/linux_x86_64/libforx_gc_runtime.a"
WORK=$(mktemp -d "${TMPDIR:-/tmp}/forx-runtime-fallback.XXXXXX")
SAVED="$WORK/libforx_gc_runtime.a"

restore() {
  if [ -f "$SAVED" ] && [ ! -f "$RUNTIME" ]; then
    mv "$SAVED" "$RUNTIME"
  fi
  rm -rf "$WORK"
}
trap restore EXIT HUP INT TERM

[ -x "$FORX" ]
[ -f "$RUNTIME" ]
mv "$RUNTIME" "$SAVED"

if ! "$FORX" run "$ROOT/examples/hello.fx" > "$WORK/actual.out"; then
  echo "Compiler failed to build the GC runtime from src/linux_x86_64." >&2
  exit 1
fi
cmp -s "$WORK/actual.out" "$ROOT/tests/expected/hello.out" || {
  echo "Fallback-compiled program output did not match the hello example." >&2
  diff -u "$ROOT/tests/expected/hello.out" "$WORK/actual.out" || true
  exit 1
}

mv "$SAVED" "$RUNTIME"
trap - EXIT HUP INT TERM
rm -rf "$WORK"
echo "runtime source fallback: passed"
