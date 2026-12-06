#!/usr/bin/env bash
# Full firmware pipeline: write -> check -> build -> verify -> pack -> emulate.
#
#   ./tools/full_pipeline.sh                 # all 6 gates (auto-unpacks vendor AliSimulator ZIP)
#   ./tools/full_pipeline.sh --label "v1"    # tag the numbered copy saved in builds/NNNN/
#   ./tools/full_pipeline.sh --no-archive    # skip saving a numbered copy to builds/
#   ./tools/full_pipeline.sh --skip-alisim   # stop after packaging (no emulator run)
#   ./tools/full_pipeline.sh --keys 09,19,44 # custom hex NEC remote key script
#   ./tools/full_pipeline.sh --no-keys       # boot & capture in AliSimulator without sending keys
#   ./tools/full_pipeline.sh --only 6/6      # run a single gate (e.g. 1/6 .. 6/6)
#   ./tools/full_pipeline.sh --dump ../vendor/dump202611220912.abs
#
# Install Python dependencies once:
#   pip install -r requirements-pipeline.txt
#
# Stages, in order: any failed stage makes the run fail.
#
#   1  check    every translation unit compiles clean (host gcc, -Werror), no
#               libc in target sources, tools valid Python/shell, packer &
#               repacker self-tests
#   2  test     11 host unit suites (db demux ir si int64 libc usb sat2ip osd menu flash_bounds)
#   3  build    LLVM build (clang + lld): 0 warnings; entry, layout, codegen
#               and flash fit verified statically (tools/verify_image.py) plus
#               linker guard negative tests (tests/test_linker_guards.py)
#   4  entries  every entry point the box needs is really in the symbol table:
#               _start, main, the cooperative tasks, the ISR-visible HAL calls
#   5  pack     flat payload -> OTA container (ALIFW01), flat 4 MiB image
#               (erased bootloader — never flash), and a 4 MiB ALi NCRC .abs
#               built from the supplied dump with our maincode LZMA-compressed
#   6  alisim   the .abs through AliSimulator's boot ROM/bootloader with CRC
#               strict, a NEC remote script, display captures, UART logs and sidecars
#
# Evidence lands under build/: stage 6 writes alisim-full/report.json,
# abs-uart.log, flat-uart.log, plus the framebuffer and display-engine PNGs
# for boot and every step of the remote script.
set -uo pipefail
FW=$(cd "$(dirname "$0")/.." && pwd)      # ali_m3510c_fw/
ROOT=$(dirname "$FW")
BUILD=$FW/build
DUMP=${DUMP:-$ROOT/vendor/dump202611220912.abs}
SKIP_ALISIM=0
ONLY=""
ALISIM_KEYS=""
NO_KEYS=0
ARCHIVE=${ARCHIVE:-1}
LABEL=${LABEL:-}
while [ $# -gt 0 ]; do
  case "$1" in
    --skip-alisim) SKIP_ALISIM=1 ;;
    --dump) DUMP=$2; shift ;;
    --only) ONLY=$2; shift ;;
    --keys) ALISIM_KEYS=$2; shift ;;
    --no-keys) NO_KEYS=1 ;;
    --no-archive) ARCHIVE=0 ;;
    --label) LABEL=$2; shift ;;
    -h|--help) sed -n '2,/^set /p' "$0" | sed '$d' | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) echo "unknown option: $1" >&2; exit 2 ;;
  esac
  shift
done

PASS=0; FAIL=0; SKIP=0
RESULTS=()
banner() { printf '\n== %s ==\n' "$*"; }
record() { RESULTS+=("$1|$2|$3"); }
run_stage() {
  local name=$1; shift
  if [ -n "$ONLY" ] && [ "$ONLY" != "${name%% *}" ] && [ "$ONLY" != "$name" ]; then
    SKIP=$((SKIP+1)); record "$name" SKIP 0s; return 0
  fi
  banner "$name"
  local start=$SECONDS
  if "$@"; then
    PASS=$((PASS+1)); record "$name" PASS "$((SECONDS-start))s"; return 0
  fi
  FAIL=$((FAIL+1)); record "$name" FAIL "$((SECONDS-start))s"
  echo "stage '$name' FAILED" >&2
  return 1
}

stage_check() { make -C "$FW" check; }
stage_test()  { make -C "$FW" test; }

stage_build() {
  "$FW/tools/build_llvm.sh" || return 1
  if [ -n "${ZIG:-}" ] || command -v zig >/dev/null 2>&1 || \
     python3 -c 'import ziglang' >/dev/null 2>&1; then
    python3 "$FW/tests/test_linker_guards.py" || return 1
  else
    echo "  · linker guards skipped (requires zig/ziglang)"
  fi
}

stage_entries() {
  local elf sym_table syms sym addr missing=0
  elf=$BUILD/llvm/ali_m3510c_fw.elf
  [ -f "$elf" ] || { echo "no ELF at $elf"; return 1; }
  sym_table=$(python3 "$FW/tools/symbols.py" "$elf") || return 1
  syms=$(printf '%s\n' "$sym_table" | awk '{print $1}' | sort)
  for sym in _start main task_ir task_demux task_ui osal_run ir_poll ir_init \
             osd_init osd_commit flash_init flash_selftest db_init \
             db_save menu_engine_init sat2ip_init ota_check; do
    addr=$(printf '%s\n' "$sym_table" | awk -v s="$sym" '$1==s{print $2; exit}')
    if [ -n "$addr" ]; then
      printf '  ok  %-18s 0x%s\n' "$sym" "$addr"
    else
      echo "  MISSING entry point: $sym"; missing=1
    fi
  done
  printf '  (%s symbols in the image)\n' "$(printf '%s\n' "$syms" | wc -l)"
  test $missing -eq 0
}

stage_pack() {
  python3 "$FW/tools/pack_fw.py" --elf-bin "$BUILD/llvm/ali_m3510c_fw.bin" \
    --out "$BUILD/full_4mb_flash.bin" --ota "$BUILD/FIRMWARE.BIN" --version 1 || return 1
  if [ ! -f "$DUMP" ]; then
    echo "no dump at $DUMP; skipping the .abs container (not a failure)"
    return 0
  fi
  python3 "$FW/tools/repack_ali_abs.py" --dump "$DUMP" \
    --firmware "$BUILD/llvm/ali_m3510c_fw.bin" \
    --output "$BUILD/ali_m3510c_fw.abs" \
    --manifest "$BUILD/ali_m3510c_fw.abs.manifest.json" || return 1
  python3 "$FW/tools/gen_alisim_sidecar.py" --abs "$BUILD/ali_m3510c_fw.abs" || return 1
  if [ "$ARCHIVE" -eq 1 ]; then
    local -a arch_args=(--abs "$BUILD/ali_m3510c_fw.abs"
                        --manifest "$BUILD/ali_m3510c_fw.abs.manifest.json")
    [ -n "$LABEL" ] && arch_args+=(--label "$LABEL")
    python3 "$FW/tools/archive_build.py" "${arch_args[@]}" || return 1
  else
    python3 "$FW/tools/sync_alisim_sidecars.py" || return 1
  fi
}

stage_alisim() {
  local src rc=0
  local -a extra_args=()
  if ! python3 -c 'import unicorn, numpy, PIL' >/dev/null 2>&1; then
    echo "error: missing AliSimulator Python dependencies (unicorn, numpy, pillow)." >&2
    echo "       install with: pip install -r $FW/requirements-pipeline.txt" >&2
    return 1
  fi
  src=$("$FW/tools/resolve_alisim.sh") || return 1
  [ -n "$ALISIM_KEYS" ] && extra_args+=(--keys "$ALISIM_KEYS")
  [ "$NO_KEYS" -eq 1 ] && extra_args+=(--no-keys)
  ALISIM_SRC="$src" python3 "$FW/tools/alisim_full_check.py" \
    --abs "$BUILD/ali_m3510c_fw.abs" \
    --flat "$BUILD/llvm/ali_m3510c_fw.bin" \
    --elf "$BUILD/llvm/ali_m3510c_fw.elf" \
    --out "$BUILD/alisim-full" \
    "${extra_args[@]}" || rc=$?
  # Attach report/UART/display evidence even on failure so broken builds stay inspectable.
  if [ "$ARCHIVE" -eq 1 ] && [ -f "$BUILD/alisim-full/report.json" ]; then
    python3 "$FW/tools/archive_build.py" \
      --attach-alisim "$BUILD/alisim-full" \
      --abs "$BUILD/ali_m3510c_fw.abs" || true
  fi
  return "$rc"
}

mkdir -p "$BUILD"
run_stage "1/6 check"   stage_check   || true
run_stage "2/6 test"    stage_test    || true
run_stage "3/6 build"   stage_build   || true
if [ "$FAIL" -gt 0 ]; then
  echo "a gate before the build failed; stopping" >&2
else
  run_stage "4/6 entries" stage_entries || true
  run_stage "5/6 pack"    stage_pack    || true
  if [ "$SKIP_ALISIM" -eq 1 ]; then
    SKIP=$((SKIP+1)); record "6/6 alisim" SKIP 0s
  else
    run_stage "6/6 alisim" stage_alisim || true
  fi
fi

printf '\n== summary ==\n'
printf '%-12s %-6s %s\n' STAGE RESULT TIME
for r in "${RESULTS[@]}"; do IFS='|' read -r n s t <<< "$r"; printf '%-12s %-6s %s\n' "$n" "$s" "$t"; done
printf '\n%d passed, %d failed, %d skipped\n' "$PASS" "$FAIL" "$SKIP"
if [ -f "$BUILD/ali_m3510c_fw.abs" ]; then
  printf 'artefacts (simulator/research only — do not flash):\n'
  printf '  4 MiB NCRC .abs : %s/ali_m3510c_fw.abs\n' "$BUILD"
  [ -f "$BUILD/ali_m3510c_fw.abs.json" ] && \
    printf '  AliSim sidecar  : %s/ali_m3510c_fw.abs.json\n' "$BUILD"
  [ -f "$ROOT/alisimulator/run_tv.py" ] && \
    printf '  AliSim app      : %s/alisimulator/ (run_tv.py / run_tv.sh / run_tv.bat)\n' "$ROOT"
  [ -f "$ROOT/alisimulator/dumps/LATEST.txt" ] && \
    printf '  auto-loaded fw  : %s/alisimulator/dumps/%s\n' "$ROOT" "$(cat "$ROOT/alisimulator/dumps/LATEST.txt")"
  [ -d "$ROOT/alisimulator/sidecars" ] && \
    printf '  sidecar folder  : %s/alisimulator/sidecars/ (index: INDEX.md)\n' "$ROOT"
  printf '  raw maincode    : %s/llvm/ali_m3510c_fw.bin\n' "$BUILD"
  printf '  ALIFW01 OTA     : %s/FIRMWARE.BIN\n' "$BUILD"
  printf '  flat 4 MiB .bin : %s/full_4mb_flash.bin (erased bootloader)\n' "$BUILD"
  [ -f "$BUILD/alisim-full/report.json" ] && \
    printf '  AliSimulator    : %s/alisim-full/{report.json,abs-uart.log,abs-*-display.png}\n' "$BUILD"
  if [ "$ARCHIVE" -eq 1 ] && [ -f "$BUILD/.last_archived.json" ]; then
    ARCH_FOLDER=$(python3 -c 'import json,sys; d=json.load(open(sys.argv[1])); print(d["folder"] + "/firmware_" + d["seq_str"] + ".abs")' "$BUILD/.last_archived.json" 2>/dev/null || true)
    [ -n "$ARCH_FOLDER" ] && printf '  archived copy   : %s (index: %s/builds/INDEX.md)\n' "$ARCH_FOLDER" "$FW"
  fi
fi
[ "$FAIL" -eq 0 ] || exit 1
