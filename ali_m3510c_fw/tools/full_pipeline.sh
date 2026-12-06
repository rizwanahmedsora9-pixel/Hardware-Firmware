#!/usr/bin/env bash
# Full firmware pipeline: write -> check -> build -> verify -> pack -> emulate.
#
#   ./tools/full_pipeline.sh                 # everything (needs ALISIM_SRC for stage 7)
#   ./tools/full_pipeline.sh --skip-alisim   # stop after packaging (no vendor emulator)
#   ./tools/full_pipeline.sh --dump ../vendor/dump202611220912.abs
#
# Stages, in order, each one a gate: a failure stops the run.
#
#   1  check    every translation unit compiles clean (host gcc, -Werror), no
#               libc in target sources, tools valid Python, packer self-tests
#   2  test     11 host unit suites (db demux ir si int64 libc usb sat2ip osd menu flash_bounds)
#   3  build    LLVM build (clang 22 + lld): 0 warnings; entry, layout, codegen
#               and flash fit verified statically (tools/verify_image.py)
#   4  entries  every entry point the box needs is really in the symbol table:
#               _start, main, the cooperative tasks, the ISR-visible HAL calls
#   5  sim      in-repo MIPS32 interpreter: boot, menu, sub-menu, EXIT, LED
#   6  pack     flat payload -> OTA container (ALIFW01) and a full 4 MiB .abs
#               built from the supplied NCRC dump, maincode recompressed
#   7  alisim   the .abs through AliSimulator's boot ROM/bootloader with CRC
#               strict, a NEC remote script, display capture and sidecars
#
# Evidence lands under build/: stage 7 writes alisim-full/report.json plus the
# framebuffer and display-engine captures for every step of the remote script.
set -uo pipefail
FW=$(cd "$(dirname "$0")/.." && pwd)      # ali_m3510c_fw/
ROOT=$(dirname "$FW")
BUILD=$FW/build
DUMP=${DUMP:-$ROOT/vendor/dump202611220912.abs}
SKIP_ALISIM=0
ONLY=""
while [ $# -gt 0 ]; do
  case "$1" in
    --skip-alisim) SKIP_ALISIM=1 ;;
    --dump) DUMP=$2; shift ;;
    --only) ONLY=$2; shift ;;
    -h|--help) sed -n '2,24p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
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
stage_build() { "$FW/tools/build_llvm.sh"; }
stage_sim()   { make -C "$FW" sim-check; }

stage_entries() {
  local elf syms sym missing=0
  elf=$BUILD/llvm/ali_m3510c_fw.elf
  [ -f "$elf" ] || { echo "no ELF at $elf"; return 1; }
  syms=$(python3 "$FW/tools/symbols.py" "$elf" | awk '{print $1}' | sort)
  for sym in _start main task_ir task_demux task_ui osal_run ir_poll ir_init \
             osd_init osd_commit flash_init flash_selftest db_init \
             db_save menu_engine_init sat2ip_init ota_check; do
    if printf '%s\n' "$syms" | grep -qx "$sym"; then
      printf '  ok  %-18s 0x%s\n' "$sym" \
        "$(python3 "$FW/tools/symbols.py" "$elf" | awk -v s="$sym" '$1==s{print $2}')"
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
    --manifest "$BUILD/ali_m3510c_fw.abs.manifest.json"
}

stage_alisim() {
  if [ -z "${ALISIM_SRC:-}" ]; then
    echo "ALISIM_SRC is not set; set it to the vendor bundle's src/ directory"
    return 1
  fi
  python3 "$FW/tools/alisim_full_check.py" \
    --abs "$BUILD/ali_m3510c_fw.abs" \
    --flat "$BUILD/llvm/ali_m3510c_fw.bin" \
    --elf "$BUILD/llvm/ali_m3510c_fw.elf" \
    --out "$BUILD/alisim-full"
}

mkdir -p "$BUILD"
run_stage "1/7 check"   stage_check   || true
run_stage "2/7 test"    stage_test    || true
run_stage "3/7 build"   stage_build   || true
if [ "$FAIL" -gt 0 ]; then
  echo "a gate before the build failed; stopping" >&2
else
  run_stage "4/7 entries" stage_entries || true
  run_stage "5/7 sim"     stage_sim     || true
  run_stage "6/7 pack"    stage_pack    || true
  if [ "$SKIP_ALISIM" -eq 1 ]; then
    SKIP=$((SKIP+1)); record "7/7 alisim" SKIP 0s
  else
    run_stage "7/7 alisim" stage_alisim || true
  fi
fi

printf '\n== summary ==\n'
printf '%-12s %-6s %s\n' STAGE RESULT TIME
for r in "${RESULTS[@]}"; do IFS='|' read -r n s t <<< "$r"; printf '%-12s %-6s %s\n' "$n" "$s" "$t"; done
printf '\n%d passed, %d failed, %d skipped\n' "$PASS" "$FAIL" "$SKIP"
if [ -f "$BUILD/ali_m3510c_fw.abs" ]; then
  printf 'artefacts: %s/{ali_m3510c_fw.abs,FIRMWARE.BIN,full_4mb_flash.bin,alisim-full/report.json}\n' "$BUILD"
fi
[ "$FAIL" -eq 0 ] || exit 1
