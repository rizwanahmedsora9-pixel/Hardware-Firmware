#!/usr/bin/env bash
# Resolve AliSimulator's src/ directory for pipeline and helper targets.
#
# Resolution order:
#   1. Explicit ALISIM_SRC environment variable (must contain simulator.py).
#   2. Ready-to-run in-repo ../alisimulator/src (tracked standalone bundle with
#      pre-synced sidecars and latest built firmware in ../alisimulator/dumps/).
#   3. Fallback: auto-extract ../vendor/AliSimulator_Repacked_Remote_App_Source.zip
#      (override with ALISIM_ZIP) into build/.alisim/ (gitignored), cached by
#      archive size + mtime.
#
# Prints the resolved src/ path on stdout; diagnostics go to stderr.
set -euo pipefail

FW=$(cd "$(dirname "$0")/.." && pwd)
ROOT=$(dirname "$FW")

if [ -n "${ALISIM_SRC:-}" ]; then
  if [ -f "$ALISIM_SRC/simulator.py" ]; then
    printf '%s\n' "$ALISIM_SRC"
    exit 0
  fi
  echo "error: ALISIM_SRC=$ALISIM_SRC does not contain simulator.py" >&2
  exit 1
fi

BUNDLED_SRC="$ROOT/alisimulator/src"
if [ -f "$BUNDLED_SRC/simulator.py" ]; then
  if [ ! -f "$ROOT/alisimulator/dumps/.managed_sidecars.json" ] && [ -f "$FW/tools/sync_alisim_sidecars.py" ]; then
    python3 "$FW/tools/sync_alisim_sidecars.py" --quiet >&2 || true
  fi
  printf '%s\n' "$BUNDLED_SRC"
  exit 0
fi

ZIP="${ALISIM_ZIP:-$ROOT/vendor/AliSimulator_Repacked_Remote_App_Source.zip}"
if [ ! -f "$ZIP" ]; then
  echo "error: ALISIM_SRC is not set, $BUNDLED_SRC is missing, and $ZIP was not found" >&2
  exit 1
fi

CACHE_DIR="${ALISIM_CACHE_DIR:-$FW/build/.alisim}"
STAMP_FILE="$CACHE_DIR/.stamp"
RESOLVED_SRC="$CACHE_DIR/AliSimulator_Repacked_Remote_App/src"

ZIP_SIG=$(python3 - "$ZIP" <<'PY'
import os, sys
st = os.stat(sys.argv[1])
print(f"{os.path.realpath(sys.argv[1])}:{st.st_size}:{st.st_mtime_ns}")
PY
)

sync_cached_sidecars() {
  local app_root="$CACHE_DIR/AliSimulator_Repacked_Remote_App"
  if [ -f "$FW/tools/sync_alisim_sidecars.py" ] && [ -d "$app_root/dumps" ]; then
    python3 "$FW/tools/sync_alisim_sidecars.py" --alisim-dir "$app_root" --symlink-builds --quiet >&2 || true
  fi
}

if [ -f "$RESOLVED_SRC/simulator.py" ] && [ -f "$STAMP_FILE" ] && [ "$(cat "$STAMP_FILE")" = "$ZIP_SIG" ]; then
  if [ ! -f "$CACHE_DIR/AliSimulator_Repacked_Remote_App/dumps/.managed_sidecars.json" ]; then
    sync_cached_sidecars
  fi
  printf '%s\n' "$RESOLVED_SRC"
  exit 0
fi

echo "Extracting bundled AliSimulator into $CACHE_DIR ..." >&2
rm -rf "$CACHE_DIR"
mkdir -p "$CACHE_DIR"
python3 - "$ZIP" "$CACHE_DIR" <<'PY'
import os, sys, zipfile
zip_path, dest = sys.argv[1], os.path.realpath(sys.argv[2])
with zipfile.ZipFile(zip_path) as zf:
    for info in zf.infolist():
        target = os.path.realpath(os.path.join(dest, info.filename))
        if target != dest and not target.startswith(dest + os.sep):
            raise SystemExit(f"error: unsafe path in archive: {info.filename!r}")
    zf.extractall(dest)
PY

if [ ! -f "$RESOLVED_SRC/simulator.py" ]; then
  echo "error: extracted archive does not contain $RESOLVED_SRC/simulator.py" >&2
  exit 1
fi

printf '%s\n' "$ZIP_SIG" > "$STAMP_FILE"
sync_cached_sidecars
printf '%s\n' "$RESOLVED_SRC"
