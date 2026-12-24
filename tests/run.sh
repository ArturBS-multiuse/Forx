#!/bin/sh
# Regression suite for the Forx toolchain.
#   examples/*.fx             builtin-only programs; output must match tests/expected/
#   examples/libraries/*.fx   programs that use ForxLibs modules; installed with frx first
#   tests/negative/*.fx       programs that must be rejected at compile time
# Environment: FORX (compiler), FRX (manager), LIBS (ForxLibs checkout; libraries are skipped if unset).
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
FORX=${FORX:-"$ROOT/bin/linux_x86_64/forx"}
FRX=${FRX:-"$FORX"}
LIBS=${LIBS:-}
[ -x "$FORX" ] || { echo "compiler not found: $FORX (set FORX)" >&2; exit 1; }

pass=0; fail=0
note_pass() { pass=$((pass + 1)); }
note_fail() { echo "FAIL: $1"; fail=$((fail + 1)); }

for src in "$ROOT"/examples/*.fx; do
  name=$(basename "$src" .fx)
  actual=$(mktemp)
  if "$FORX" run "$src" > "$actual" 2>/dev/null && cmp -s "$actual" "$ROOT/tests/expected/$name.out"; then note_pass; else note_fail "example $name"; fi
  rm -f "$actual"
done

if [ -n "$LIBS" ] && [ -d "$LIBS" ]; then
  work=$(mktemp -d)
  # Serve a fixed file so the curl example's output is deterministic.
  mkdir -p "$work/www" && echo "hello from the local test server" > "$work/www/hello.txt"
  (cd "$work/www" && exec python3 -m http.server 18765 --bind 127.0.0.1 >/dev/null 2>&1) &
  server=$!
  sleep 1
  export FORX_EXAMPLE_URL="http://127.0.0.1:18765/hello.txt"
  export FORX_COMPILER="$FORX"
  export XDG_CONFIG_HOME="$work/config"
  mkdir -p "$XDG_CONFIG_HOME/forx"
  printf '{"Modules Location": "%s"}\n' "$LIBS" > "$XDG_CONFIG_HOME/forx/config.json"
  for src in "$ROOT"/examples/libraries/*.fx; do
    name=$(basename "$src" .fx)
    proj="$work/proj-$name"
    mkdir -p "$proj"
    printf '{"manifestVersion":1,"name":"%s","version":"0.1.0","dependencies":{"math":{},"os":{},"curl":{}}}\n' "$name" > "$proj/moma"
    cp "$src" "$proj/main.fx"
    actual="$work/$name.actual"
    if (cd "$proj" && "$FRX" install >/dev/null && "$FRX" run > "$actual" 2>/dev/null) && cmp -s "$actual" "$ROOT/tests/expected/libraries/$name.out"; then
      note_pass
    else
      note_fail "library example $name"
    fi
  done
  kill "$server" 2>/dev/null || true
  rm -rf "$work"
else
  echo "skipping library examples (set LIBS to a ForxLibs checkout)"
fi

for src in "$ROOT"/tests/negative/*.fx; do
  name=$(basename "$src" .fx)
  if FORX_VERBOSE=1 "$FORX" run "$src" > /dev/null 2>&1; then
    note_fail "negative case accepted: $name"
  else
    note_pass
  fi
done

# Import syntax: quoted paths, unquoted module names, selective imports,
# namespace/function aliases, and extern declarations linked to a Forx module.
imports_actual=$(mktemp)
imports_error=$(mktemp)
if FORX_VERBOSE=1 "$FORX" run "$ROOT/tests/imports.fx" > "$imports_actual" 2> "$imports_error"; then
  if cmp -s "$imports_actual" "$ROOT/tests/expected/imports.out"; then
    note_pass
  else
    diff -u "$ROOT/tests/expected/imports.out" "$imports_actual" || true
    note_fail "module import syntax output"
  fi
else
  cat "$imports_error"
  note_fail "module import syntax and extern source binding"
fi
rm -f "$imports_actual" "$imports_error"

# Builtin time namespace: namespace calls and selective aliases use millisecond delays.
time_actual=$(mktemp)
time_error=$(mktemp)
if FORX_VERBOSE=1 "$FORX" run "$ROOT/tests/time.fx" > "$time_actual" 2> "$time_error"; then
  if [ "$(cat "$time_actual")" = "time-ok" ]; then
    note_pass
  else
    cat "$time_actual"
    note_fail "builtin time namespace output"
  fi
else
  cat "$time_error"
  note_fail "builtin time namespace"
fi
rm -f "$time_actual" "$time_error"

# Builtin string and string.regex namespaces, including aliases and regex matching.
string_actual=$(mktemp)
string_error=$(mktemp)
if FORX_VERBOSE=1 "$FORX" run "$ROOT/tests/string.fx" > "$string_actual" 2> "$string_error"; then
  if cmp -s "$ROOT/tests/expected/string.out" "$string_actual"; then
    note_pass
  else
    diff -u "$ROOT/tests/expected/string.out" "$string_actual" || true
    note_fail "builtin string and regex output"
  fi
else
  cat "$string_error"
  note_fail "builtin string and regex namespaces"
fi
rm -f "$string_actual" "$string_error"

# Transformation masks: inline and reusable masks, nested calls, and awaited promises.
masks_actual=$(mktemp)
masks_error=$(mktemp)
if FORX_VERBOSE=1 "$FORX" run "$ROOT/tests/masks.fx" > "$masks_actual" 2> "$masks_error"; then
  if cmp -s "$ROOT/tests/expected/masks.out" "$masks_actual"; then
    note_pass
  else
    diff -u "$ROOT/tests/expected/masks.out" "$masks_actual" || true
    note_fail "transformation masks output"
  fi
else
  cat "$masks_error"
  note_fail "transformation masks"
fi
rm -f "$masks_actual" "$masks_error"

# Native async functions, typed promises, float64 results, nested awaits, and cleanup.
async_actual=$(mktemp)
async_error=$(mktemp)
if FORX_VERBOSE=1 "$FORX" run "$ROOT/tests/async.fx" > "$async_actual" 2> "$async_error"; then
  if cmp -s "$ROOT/tests/expected/async.out" "$async_actual"; then
    note_pass
  else
    diff -u "$ROOT/tests/expected/async.out" "$async_actual" || true
    note_fail "async/await output"
  fi
else
  cat "$async_error"
  note_fail "async/await runtime"
fi
rm -f "$async_actual" "$async_error"

# Promise continuations, already-resolved promises, branch-sensitive await, and nested self methods.
for name in when when-immediate async-branches self-nested-method; do
  actual=$(mktemp)
  error=$(mktemp)
  if FORX_VERBOSE=1 "$FORX" run "$ROOT/tests/$name.fx" > "$actual" 2> "$error"; then
    if cmp -s "$ROOT/tests/expected/$name.out" "$actual"; then
      note_pass
    else
      diff -u "$ROOT/tests/expected/$name.out" "$actual" || true
      note_fail "$name output"
    fi
  else
    cat "$error"
    note_fail "$name runtime"
  fi
  rm -f "$actual" "$error"
done

# Struct methods, implicit self, and transparent derived type aliases.
for name in struct-methods struct-methods-sync struct-methods-async struct-methods-async-const async-struct-parameter derived-types; do
  actual=$(mktemp)
  if FORX_VERBOSE=1 "$FORX" run "$ROOT/tests/$name.fx" > "$actual" 2>&1 && cmp -s "$actual" "$ROOT/tests/expected/$name.out"; then
    note_pass
  else
    cat "$actual"
    note_fail "$name regression"
  fi
  rm -f "$actual"
done

# Five progressively more complete language integration programs.
for name in suite-01-foundations suite-02-control-errors suite-03-arrays-strings-masks suite-04-structs-files-modules suite-05-concurrency-network; do
  actual=$(mktemp)
  error=$(mktemp)
  if FORX_VERBOSE=1 "$FORX" run "$ROOT/tests/$name.fx" > "$actual" 2> "$error"; then
    if cmp -s "$ROOT/tests/expected/$name.out" "$actual"; then
      note_pass
    else
      diff -u "$ROOT/tests/expected/$name.out" "$actual" || true
      note_fail "$name output"
    fi
  else
    cat "$error"
    note_fail "$name runtime"
  fi
  rm -f "$actual" "$error"
done
rm -f "$ROOT/tests/.forx-suite-file.tmp"

# A 12-byte local slot plus the hidden defer-mark slot rounds to a 32-byte frame.
layout_work=$(mktemp -d)
if "$FORX" build "$ROOT/tests/reservation-layout.fx" -o "$layout_work/layout" --emit-asm >/dev/null 2>&1; then
  frame=$(awk '/^main:$/ { in_main=1; next } in_main && /sub rsp, [0-9]+/ { sub(/^.*sub rsp, /, ""); sub(/[^0-9].*$/, ""); print; exit }' "$layout_work/layout.s")
  if [ "$frame" = "32" ]; then note_pass; else note_fail "12-byte reservation layout (expected 32-byte aligned frame, got '$frame')"; fi
else
  note_fail "reservation layout program did not build"
fi
rm -rf "$layout_work"

echo "passed: $pass  failed: $fail"
[ "$fail" -eq 0 ]
