#!/bin/sh
# Install the Forx 1.0.01 compiler, the frx manager, and their dependencies.
#
#   ./install.sh                     install dependencies, then Forx
#   ./install.sh --no-deps           install Forx only (dependencies already present)
#   ./install.sh --benchmark-deps    also install languages used by the benchmark
#   ./install.sh --dry-run           print what would be installed; change nothing
#   ./install.sh --uninstall         remove the installed files (see uninstall.sh)
set -eu

PREFIX=${PREFIX:-/usr/local}
BINDIR=${BINDIR:-$PREFIX/bin}
LIBDIR=${LIBDIR:-$PREFIX/lib/forx}
DESTDIR=${DESTDIR:-}
SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)

INSTALL_DEPS=1
BENCHMARK_DEPS=0
DRY_RUN=0

usage() { sed -n '2,8p' "$0" | sed 's/^# \{0,1\}//'; }
for arg in "$@"; do
  case "$arg" in
    --no-deps) INSTALL_DEPS=0 ;;
    --benchmark-deps) BENCHMARK_DEPS=1 ;;
    --dry-run) DRY_RUN=1 ;;
    --uninstall) exec sh "$SCRIPT_DIR/uninstall.sh" ;;
    -h|--help) usage; exit 0 ;;
    *) echo "unknown option: $arg" >&2; usage >&2; exit 2 ;;
  esac
done

case "$(uname -s):$(uname -m)" in
  Linux:x86_64|Linux:amd64) ;;
  *) echo "Forx 1.0.01 prebuilt release supports Linux x86-64 only." >&2; exit 1 ;;
esac

for file in \
  "$SCRIPT_DIR/bin/forx-linux-x86_64" \
  "$SCRIPT_DIR/bin/libforx_net_runtime.a" \
  "$SCRIPT_DIR/bin/libforx_container_runtime.a" \
  "$SCRIPT_DIR/bin/libforx_fs_runtime.a" \
  "$SCRIPT_DIR/bin/libforx_gc_runtime.a"; do
  if [ ! -f "$file" ]; then
    echo "Required release file is missing: $file" >&2
    exit 1
  fi
done

CORE_APT="build-essential binutils git libcurl4-openssl-dev libssl-dev"
CORE_DNF="gcc binutils make git libcurl-devel openssl-devel"
CORE_PACMAN="base-devel git curl openssl"
BENCH_APT="python3 nodejs default-jdk-headless golang-go rustc"
BENCH_DNF="python3 nodejs java-latest-openjdk-devel golang rust"
BENCH_PACMAN="python nodejs jdk-openjdk go rust"

detect_manager() {
  if command -v apt-get >/dev/null 2>&1; then echo apt
  elif command -v dnf >/dev/null 2>&1; then echo dnf
  elif command -v pacman >/dev/null 2>&1; then echo pacman
  else echo none; fi
}

SUDO=""
if [ "$(id -u)" -ne 0 ] && [ -z "$DESTDIR" ] && command -v sudo >/dev/null 2>&1; then
  SUDO=sudo
fi
if [ "$(id -u)" -ne 0 ] && [ -z "$SUDO" ] && [ -z "$DESTDIR" ] && [ "$DRY_RUN" -eq 0 ]; then
  echo "Installing into $PREFIX requires root or sudo. Re-run with sudo, or set DESTDIR for package staging." >&2
  exit 1
fi
if [ "$(id -u)" -ne 0 ] && [ -z "$SUDO" ] && [ "$INSTALL_DEPS" -eq 1 ] && [ "$DRY_RUN" -eq 0 ]; then
  echo "Root or sudo is needed to install dependencies. Re-run as root, or use --no-deps." >&2
  exit 1
fi
run() {
  if [ "$DRY_RUN" -eq 1 ]; then printf '[dry-run]'; printf ' %s' "$@"; printf '\n'
  else "$@"; fi
}
run_privileged() {
  if [ -n "$DESTDIR" ] || [ -z "$SUDO" ]; then run "$@"
  else run "$SUDO" "$@"; fi
}
install_packages() {
  manager=$(detect_manager)
  case "$manager" in
    apt)
      if [ -n "$SUDO" ]; then run sudo apt-get update; else run apt-get update; fi
      if [ -n "$SUDO" ]; then run sudo env DEBIAN_FRONTEND=noninteractive apt-get install -y "$@"
      else run env DEBIAN_FRONTEND=noninteractive apt-get install -y "$@"; fi ;;
    dnf) if [ -n "$SUDO" ]; then run sudo dnf install -y "$@"; else run dnf install -y "$@"; fi ;;
    pacman) if [ -n "$SUDO" ]; then run sudo pacman -S --needed --noconfirm "$@"; else run pacman -S --needed --noconfirm "$@"; fi ;;
    none) echo "No supported package manager (apt, dnf, pacman). Install these manually: $*" >&2; exit 1 ;;
  esac
}

if [ "$INSTALL_DEPS" -eq 1 ]; then
  case "$(detect_manager)" in
    apt) core=$CORE_APT; bench=$BENCH_APT ;;
    dnf) core=$CORE_DNF; bench=$BENCH_DNF ;;
    pacman) core=$CORE_PACMAN; bench=$BENCH_PACMAN ;;
    *) core=""; bench="" ;;
  esac
  if [ "$(detect_manager)" = none ] && [ "$DRY_RUN" -eq 0 ]; then
    echo "No supported package manager found (apt, dnf, pacman). Use --no-deps after installing dependencies manually." >&2
    exit 1
  fi
  echo "Installing build dependencies: $core"
  # shellcheck disable=SC2086
  install_packages $core
  if [ "$BENCHMARK_DEPS" -eq 1 ]; then
    echo "Installing benchmark languages: $bench"
    # shellcheck disable=SC2086
    install_packages $bench
  fi
fi

if [ "$DRY_RUN" -eq 0 ] && [ "$INSTALL_DEPS" -eq 0 ]; then
  for tool in cc as ld git; do
    if ! command -v "$tool" >/dev/null 2>&1; then
      echo "Dependency check failed: '$tool' is not on PATH." >&2
      echo "Install the compiler/linker tools or run ./install.sh without --no-deps." >&2
      exit 1
    fi
  done
fi

# The executable is installed as a real file in BINDIR, not a symlink to LIBDIR.
# Runtime archives remain in LIBDIR and are found relative to the executable prefix.
run_privileged mkdir -p "$DESTDIR$BINDIR" "$DESTDIR$LIBDIR"
# Remove a stale symlink created by previous releases before installing the real binary.
if [ -L "$DESTDIR$BINDIR/forx" ]; then
  run_privileged rm -f "$DESTDIR$BINDIR/forx"
fi
# Remove the old compiler copy formerly stored beside the runtime archives.
run_privileged rm -f "$DESTDIR$LIBDIR/forx"
run_privileged install -m 0755 "$SCRIPT_DIR/bin/forx-linux-x86_64" "$DESTDIR$BINDIR/forx"
run_privileged install -m 0644 "$SCRIPT_DIR/bin/libforx_net_runtime.a" "$DESTDIR$LIBDIR/libforx_net_runtime.a"
run_privileged install -m 0644 "$SCRIPT_DIR/bin/libforx_container_runtime.a" "$DESTDIR$LIBDIR/libforx_container_runtime.a"
run_privileged install -m 0644 "$SCRIPT_DIR/bin/libforx_fs_runtime.a" "$DESTDIR$LIBDIR/libforx_fs_runtime.a"
run_privileged install -m 0644 "$SCRIPT_DIR/bin/libforx_gc_runtime.a" "$DESTDIR$LIBDIR/libforx_gc_runtime.a"
# The source repository does not ship the separate frx project manager.
# Release bundles may include bin/frx; install it when available.
if [ -f "$SCRIPT_DIR/bin/frx" ]; then
  run_privileged install -m 0755 "$SCRIPT_DIR/bin/frx" "$DESTDIR$BINDIR/frx"
fi
run_privileged sh -c 'printf "%s\\n" "Forx 1.0.01" > "$1"' sh "$DESTDIR$LIBDIR/.forx-release-managed"

if [ "$DRY_RUN" -eq 1 ]; then
  echo "Dry run complete. Nothing was installed."
  exit 0
fi

printf 'Forx 1.0.01 (Oficial) installed.\n'
printf 'Compiler: %s/forx\n' "$BINDIR"
printf 'Runtime libraries: %s\n' "$LIBDIR"
if [ -f "$SCRIPT_DIR/bin/frx" ]; then
  printf 'Project manager: %s/frx\n' "$BINDIR"
  printf 'Try: %s/forx --version and %s/frx doctor\n' "$BINDIR" "$BINDIR"
else
  printf 'Note: frx is not included in this source checkout; the Forx compiler is installed without the project manager.\n'
  printf 'Try: %s/forx --version\n' "$BINDIR"
fi
