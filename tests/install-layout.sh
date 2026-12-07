#!/bin/sh
# End-to-end test for the installed CLI layout, including a DESTDIR package stage.
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
WORK=$(mktemp -d "${TMPDIR:-/tmp}/forx-install-test.XXXXXX")
trap 'rm -rf "$WORK"' EXIT HUP INT TERM

STAGE="$WORK/stage"
[ -f "$ROOT/bin/forx-linux-x86_64" ]
[ -x "$ROOT/bin/forx-linux-x86_64" ]
DESTDIR="$STAGE" sh "$ROOT/install.sh" --no-deps
FORX="$STAGE/usr/local/bin/forx"
FRX="$STAGE/usr/local/bin/frx"
LIBDIR="$STAGE/usr/local/lib/forx"

[ -f "$FORX" ]
[ -x "$FORX" ]
[ ! -L "$FORX" ]
[ -L "$FRX" ]
[ "$(readlink "$FRX")" = "forx" ]
[ "$("$FRX" --version)" = "Forx 1.0.01 (Oficial)" ]
[ -f "$LIBDIR/libforx_gc_runtime.a" ]
[ -f "$LIBDIR/libforx_fs_runtime.a" ]
[ -f "$LIBDIR/libforx_container_runtime.a" ]
[ -f "$LIBDIR/libforx_net_runtime.a" ]
[ "$($FORX --version)" = "Forx 1.0.01 (Oficial)" ]

# The binary must locate its GC runtime from ../lib/forx even when invoked by absolute path.
if ! FORX_VERBOSE=1 "$FORX" run "$ROOT/examples/hello.fx" > "$WORK/direct.out"; then
  echo "Direct compiler invocation failed." >&2
  exit 1
fi
if ! cmp -s "$WORK/direct.out" "$ROOT/tests/expected/hello.out"; then
  echo "Direct compiler output did not match the hello example." >&2
  diff -u "$ROOT/tests/expected/hello.out" "$WORK/direct.out" || true
  exit 1
fi

# The same must work when the command is resolved by PATH (argv[0] may be just "forx").
if ! PATH="$STAGE/usr/local/bin:$PATH" forx run "$ROOT/examples/hello.fx" > "$WORK/path.out"; then
  echo "PATH-resolved compiler invocation failed." >&2
  exit 1
fi
if ! cmp -s "$WORK/path.out" "$ROOT/tests/expected/hello.out"; then
  echo "PATH-resolved compiler output did not match the hello example." >&2
  diff -u "$ROOT/tests/expected/hello.out" "$WORK/path.out" || true
  exit 1
fi
if ! PATH="$STAGE/usr/local/bin:$PATH" frx run "$ROOT/examples/hello.fx" > "$WORK/frx-path.out"; then
  echo "frx could not run a standalone source file." >&2
  exit 1
fi
if ! cmp -s "$WORK/frx-path.out" "$ROOT/tests/expected/hello.out"; then
  echo "frx and forx produced different standalone output." >&2
  diff -u "$WORK/path.out" "$WORK/frx-path.out" || true
  exit 1
fi

# Both command names expose the same project workflow.
PROJECT="$WORK/project"
PATH="$STAGE/usr/local/bin:$PATH" forx init "$PROJECT" --name install-test >/dev/null
[ -f "$PROJECT/main.fx" ]
[ -f "$PROJECT/moma" ]
[ -d "$PROJECT/fxm" ]
[ -d "$PROJECT/build" ]
if ! (cd "$PROJECT" && PATH="$STAGE/usr/local/bin:$PATH" frx install > /dev/null); then
  echo "frx install failed for a newly initialized project." >&2
  exit 1
fi
if ! (cd "$PROJECT" && PATH="$STAGE/usr/local/bin:$PATH" frx run > "$WORK/project.out"); then
  echo "frx run failed for a newly initialized project." >&2
  exit 1
fi
if ! cmp -s "$WORK/project.out" "$ROOT/tests/expected/hello.out"; then
  echo "Project-manager output did not match the hello example." >&2
  diff -u "$ROOT/tests/expected/hello.out" "$WORK/project.out" || true
  exit 1
fi
if ! (cd "$PROJECT" && PATH="$STAGE/usr/local/bin:$PATH" forx build >/dev/null); then
  echo "forx build failed inside an initialized project." >&2
  exit 1
fi
[ -x "$PROJECT/build/project" ] || [ -x "$PROJECT/build/install-test" ]

# Uninstalling a staged installation removes only managed command and runtime files.
DESTDIR="$STAGE" sh "$ROOT/uninstall.sh" >/dev/null
[ ! -e "$FORX" ]
[ ! -e "$FRX" ]
[ ! -L "$FRX" ]
[ ! -e "$LIBDIR/libforx_gc_runtime.a" ]
# Uninstall must preserve user project files while removing only the staged installation.
[ -d "$WORK/project" ]
[ -f "$WORK/project/main.fx" ]

echo "install layout: passed"
