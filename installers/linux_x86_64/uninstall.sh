#!/bin/sh
set -eu

PREFIX=${PREFIX:-/usr/local}
BINDIR=${BINDIR:-$PREFIX/bin}
LIBDIR=${LIBDIR:-$PREFIX/lib/forx}
DESTDIR=${DESTDIR:-}

FRX_PATH="$DESTDIR$BINDIR/frx"
FORX_PATH="$DESTDIR$BINDIR/forx"
MARKER="$DESTDIR$LIBDIR/.forx-release-managed"

if [ -f "$MARKER" ]; then
  # Remove only the frx alias created by this installer (or the legacy managed
  # launcher); leave unrelated user commands with the same name untouched.
  if [ -L "$FRX_PATH" ] && [ "$(readlink "$FRX_PATH")" = "forx" ]; then
    rm -f "$FRX_PATH"
  elif [ -f "$FRX_PATH" ] && grep -q 'Forx release installer managed CLI entry point' "$FRX_PATH"; then
    rm -f "$FRX_PATH"
  fi
  if [ -f "$FORX_PATH" ]; then rm -f "$FORX_PATH"; fi
  rm -f "$MARKER" \
    "$DESTDIR$LIBDIR/forx" \
    "$DESTDIR$LIBDIR/libforx_net_runtime.a" \
    "$DESTDIR$LIBDIR/libforx_container_runtime.a" \
    "$DESTDIR$LIBDIR/libforx_fs_runtime.a" \
    "$DESTDIR$LIBDIR/libforx_gc_runtime.a"
  rmdir "$DESTDIR$LIBDIR" 2>/dev/null || true
fi

printf 'Forx compiler and managed runtime files removed.\n'
printf 'Projects and ~/.config/forx configuration were left untouched.\n'
