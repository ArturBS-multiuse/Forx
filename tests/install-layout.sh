#!/bin/sh
# End-to-end test for the installed CLI layout, including a DESTDIR package stage.
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
WORK=$(mktemp -d "${TMPDIR:-/tmp}/forx-install-test.XXXXXX")
trap 'rm -rf "$WORK"' EXIT HUP INT TERM

STAGE="$WORK/stage"
DESTDIR="$STAGE" "$ROOT/install.sh" --no-deps
FORX="$STAGE/usr/local/bin/forx"
FRX="$STAGE/usr/local/bin/frx"
LIBDIR="$STAGE/usr/local/lib/forx"

[ -f "$FORX" ]
[ -x "$FORX" ]
[ ! -L "$FORX" ]
[ -x "$FRX" ]
[ -f "$LIBDIR/libforx_gc_runtime.a" ]
[ -f "$LIBDIR/libforx_net_runtime.a" ]
[ "$($FORX --version)" = "Forx 0.1.00 (Oficial)" ]
[ "$("$FRX" --version)" = "frx 0.1.00" ]

# The binary must locate its GC runtime from ../lib/forx even when invoked by absolute path.
"$FORX" run "$ROOT/examples/hello.fx" > "$WORK/direct.out"
cmp -s "$WORK/direct.out" "$ROOT/tests/expected/hello.out"

# The same must work when the command is resolved by PATH (argv[0] may be just "forx").
PATH="$STAGE/usr/local/bin:$PATH" forx run "$ROOT/examples/hello.fx" > "$WORK/path.out"
cmp -s "$WORK/path.out" "$ROOT/tests/expected/hello.out"

# frx must discover the colocated compiler and run a fresh project by PATH lookup too.
export XDG_CONFIG_HOME="$WORK/config"
PATH="$STAGE/usr/local/bin:$PATH" frx init "$WORK/project" >/dev/null
(cd "$WORK/project" && PATH="$STAGE/usr/local/bin:$PATH" frx run) >/dev/null

# Uninstalling a staged installation removes only managed command and runtime files.
DESTDIR="$STAGE" "$ROOT/uninstall.sh" >/dev/null
[ ! -e "$FORX" ]
[ ! -e "$FRX" ]
[ ! -e "$LIBDIR/libforx_gc_runtime.a" ]
[ -f "$WORK/project/main.fx" ]

echo "install layout: passed"
