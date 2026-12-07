#!/bin/sh
# Verify that frx install downloads the official library repository automatically.
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
FORX=${FORX:-"$ROOT/bin/forx-linux-x86_64"}
FRX=${FRX:-"$FORX"}
[ -x "$FRX" ] || { echo "Forx CLI not found: $FRX" >&2; exit 1; }

WORK=$(mktemp -d "${TMPDIR:-/tmp}/forx-library-fetch.XXXXXX")
trap 'rm -rf "$WORK"' EXIT HUP INT TERM

PROJECT="$WORK/project"
mkdir -p "$PROJECT"
cat > "$PROJECT/moma" <<'JSON'
{
  "manifestVersion": 1,
  "name": "automatic-library-fetch",
  "version": "0.1.0",
  "dependencies": {
    "math": {}
  }
}
JSON

# Deliberately start with empty XDG locations and do not run "libs sync".
(
  export XDG_CONFIG_HOME="$WORK/config"
  export XDG_DATA_HOME="$WORK/data"
  cd "$PROJECT"
  "$FRX" install
)

MODULES="$WORK/data/forx/modules"
[ -d "$MODULES/.git" ]
[ -f "$MODULES/math/main.fx" ]
[ -f "$MODULES/math/module.json" ]
[ -f "$PROJECT/fxm/math/main.fx" ]
[ -f "$PROJECT/fxm/math/module.json" ]

REMOTE=$(git -C "$MODULES" remote get-url origin)
case "$REMOTE" in
  https://github.com/ArturBS-multiuse/ForxLibs.git) ;;
  *) echo "Unexpected library repository: $REMOTE" >&2; exit 1 ;;
esac

echo "automatic official library fetch: passed"
