#!/usr/bin/env bash
# Build the firmware with LLVM (clang + ld.lld + llvm-objcopy).
#
#   ./tools/build_llvm.sh              build into build/llvm/
#   ./tools/build_llvm.sh --4mb        also pack build/llvm/full_4mb_flash.bin
#   ./tools/build_llvm.sh --clean
#
# Toolchain discovery, in order: $CLANG (a real clang with ld.lld and llvm-objcopy
# on PATH), $ZIG, then the `ziglang` Python package, which ships clang 22, LLD and
# objcopy in one binary. The target triple follows the driver: stock clang takes
# --target=mipsel-unknown-none-elf, the zig driver wants mipsel-freestanding (it
# rejects '-elf' suffixes but resolves to the same machine). Override with
# TARGET=... if you know better.
set -euo pipefail
cd "$(dirname "$0")/.."

BUILD=build/llvm
BUILD_DATE=${BUILD_DATE:-$(date -u +%Y-%m-%d)}

WANT4MB=0
for a in "$@"; do
  case "$a" in
    --4mb) WANT4MB=1 ;;
    --clean) rm -rf "$BUILD"; echo "cleaned $BUILD"; exit 0 ;;
    -h|--help) sed -n '2,/^set -euo/p' "$0" | sed '$d' | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) echo "unknown option: $a" >&2; exit 2 ;;
  esac
done

# --- toolchain ---------------------------------------------------------------
DEFAULT_TARGET=mipsel-freestanding
if [ -n "${CLANG:-}" ] && command -v "${CLANG}" >/dev/null 2>&1; then
  CC=("$CLANG")
  LD=("${CLANG}")
  OBJCOPY=("${OBJCOPY:-llvm-objcopy}")
  DEFAULT_TARGET=mipsel-unknown-none-elf
  command -v "${OBJCOPY[0]}" >/dev/null 2>&1 ||
    { echo "error: ${OBJCOPY[0]} not found (set OBJCOPY=...)" >&2; exit 1; }
  command -v ld.lld >/dev/null 2>&1 ||
    { echo "error: ld.lld not found; -fuse-ld=lld needs it on PATH" >&2; exit 1; }
  TOOLCHAIN="clang ($("$CLANG" --version 2>/dev/null | head -1))"
elif [ -n "${ZIG:-}" ]; then
  CC=("$ZIG" cc)
  LD=("$ZIG" cc)
  OBJCOPY=("$ZIG" objcopy)
  TOOLCHAIN="zig cc ($("$ZIG" cc --version 2>&1 | head -1))"
else
  ZIG_PY="$(python3 -c 'import ziglang, os; print(os.path.join(os.path.dirname(ziglang.__file__), "zig"))' 2>/dev/null || true)"
  if [ -n "$ZIG_PY" ] && [ -x "$ZIG_PY" ]; then
    CC=("$ZIG_PY" cc)
    LD=("$ZIG_PY" cc)
    OBJCOPY=("$ZIG_PY" objcopy)
    TOOLCHAIN="zig cc ($("$ZIG_PY" cc --version 2>&1 | head -1))"
  else
    cat >&2 <<'MSG'
No LLVM toolchain found.

  pip install ziglang                # ships clang + LLD + objcopy (easiest)
  # or a system LLVM: apt-get install clang lld llvm; export CLANG=clang-19
MSG
    exit 1
  fi
fi

TARGET=${TARGET:-$DEFAULT_TARGET}

echo "toolchain : $TOOLCHAIN"
echo "target    : $TARGET (mips32r2, o32, soft-float)"
echo "build date: $BUILD_DATE"

# --- flags -------------------------------------------------------------------
# The required flag set, verbatim, plus the deviations that are load-bearing.
# Each one is explained in docs/BUILD.md; in short:
#   -mno-gpopt     clang turns on $gp-relative small-data access by default and then
#                  warns "cannot use small-data accesses for '-mabicalls'". With -G 0
#                  there is no small data, so turning it off is both correct and quiet.
#   -fno-unwind..  the zig driver forces -funwind-tables=2, which puts .pdr/.eh_frame
#                  in the image.
#   -Werror        the requirement is zero warnings, so a warning must fail the build.
#   -DFW_BUILD_D.  __DATE__ is rejected under -Werror=date-time; the date is a build
#                  input instead, which also keeps the build reproducible.
CFLAGS=(
  --target=$TARGET -march=mips32r2 -mabi=32
  -msoft-float -ffreestanding -nostdlib -fno-builtin
  -mno-abicalls -fno-pic -G 0 -mno-gpopt
  -fno-unwind-tables -fno-asynchronous-unwind-tables
  -O2 -std=c99 -Wall -Wextra -Werror
  -I. -Ios -Idrivers -Iapp -Inet
  -DFW_BUILD_DATE="\"$BUILD_DATE\""
  -ffunction-sections -fdata-sections
)
# Optional board overrides without editing tracked sources, e.g.:
#   EXTRA_CFLAGS="-DIR_DEFAULT_BACKEND=2 -DCH455_LEFTMOST_DIG=0" ./tools/build_llvm.sh
if [ -n "${EXTRA_CFLAGS:-}" ]; then
  read -r -a EXTRA_ARR <<< "$EXTRA_CFLAGS"
  CFLAGS+=("${EXTRA_ARR[@]}")
fi
ASFLAGS=(
  --target=$TARGET -march=mips32r2 -mabi=32 -msoft-float -mno-abicalls -fno-pic -G 0
  -mno-gpopt -I.
)
LDFLAGS=(
  --target=$TARGET -march=mips32r2 -mabi=32 -nostdlib -fuse-ld=lld
  -Wl,-T,linker.ld -Wl,--gc-sections -Wl,--build-id=none
  # The driver defaults to -e __start; this image's entry is _start (see crt0.S).
  -Wl,-e,_start
  # ld.lld's -Map is not forwarded by the `zig cc` driver, but --print-map is, and
  # it carries the same information; the script redirects it to fw.map below.
  -Wl,--print-map
)

mkdir -p "$BUILD"
OBJS=()

# --- compile -----------------------------------------------------------------
for src in main.c os/*.c drivers/*.c app/*.c net/*.c; do
  obj="$BUILD/$(echo "$src" | tr '/' '_' | sed 's/\.c$/.o/')"
  "${CC[@]}" "${CFLAGS[@]}" -MMD -MP -c "$src" -o "$obj"
  OBJS+=("$obj")
done

for src in boot/*.S; do
  obj="$BUILD/$(basename "$src" .S).o"
  "${CC[@]}" "${ASFLAGS[@]}" -c "$src" -o "$obj"
  OBJS+=("$obj")
done
echo "compiled  : ${#OBJS[@]} objects, zero warnings"

# --- link --------------------------------------------------------------------
"${LD[@]}" "${OBJS[@]}" "${LDFLAGS[@]}" -o "$BUILD/ali_m3510c_fw.elf" > "$BUILD/fw.map"

# --- extract -----------------------------------------------------------------
"${OBJCOPY[@]}" -O binary "$BUILD/ali_m3510c_fw.elf" "$BUILD/ali_m3510c_fw.bin"

echo "linked    : $BUILD/ali_m3510c_fw.elf   (map: $BUILD/fw.map)"
python3 - "$BUILD/ali_m3510c_fw.elf" <<'PY'
import sys, struct
path = sys.argv[1]
data = open(path, "rb").read()
# Minimal ELF32 LE section table reader: report what the linker produced.
e_shoff, = struct.unpack_from("<I", data, 0x20)
e_shentsize, e_shnum, e_shstrndx = struct.unpack_from("<HHH", data, 0x2E)
strtab_off, = struct.unpack_from("<I", data, e_shoff + e_shstrndx * e_shentsize + 0x10)
def name(off):
    end = data.index(b"\0", strtab_off + off)
    return data[strtab_off + off:end].decode()
total = 0
for i in range(e_shnum):
    base = e_shoff + i * e_shentsize
    nm, typ, flags, addr, off, size = struct.unpack_from("<IIIIII", data, base)
    if typ != 8:                       # SHT_NOBITS occupies no file space
        total += size
    if typ in (1, 8) and size:
        print(f"  {name(nm):<18} 0x{addr:08X}  {size:>7} bytes")
print(f"  sections in image: {total} bytes")
PY

SIZE=$(stat -c %s "$BUILD/ali_m3510c_fw.bin")
printf 'image     : %s bytes (%s of 3584 KiB partition used)\n' "$SIZE" \
  "$(awk -v s="$SIZE" 'BEGIN{printf "%.1f%%", s*100/3670016}')"

if [ "$SIZE" -gt 3670016 ]; then
  echo "error: image exceeds the maincode partition (0x20000-0x39FFFF)" >&2
  exit 1
fi

# --- static verification ------------------------------------------------------
python3 tools/verify_image.py "$BUILD/ali_m3510c_fw.elf"

if [ "$WANT4MB" -eq 1 ]; then
  python3 tools/pack_fw.py --elf-bin "$BUILD/ali_m3510c_fw.bin" --out "$BUILD/full_4mb_flash.bin"
fi
