#!/bin/sh
# Locate (or explain how to build) a MIPS32 little-endian bare-metal toolchain.
#
#   ./tools/setup_toolchain.sh           # detect and report
#   ./tools/setup_toolchain.sh --check   # also compile a probe with the exact flags
#   ./tools/setup_toolchain.sh --print   # only print the exports to eval
#
# Two toolchains work:
#   * mipsel-elf-*        — bare metal, no libc, what the Makefile defaults to
#   * mipsel-linux-gnu-*  — Debian/Ubuntu package, works with -nostdlib
#
# Nothing here downloads anything. If no toolchain is found, this script prints
# the two supported ways to get one and exits non-zero: a firmware build that
# silently used the host gcc would produce x86 code, not a firmware.
set -u

CHECK=0
PRINT=0
for arg in "$@"; do
    case "$arg" in
        --check) CHECK=1 ;;
        --print) PRINT=1 ;;
        -h|--help) sed -n '2,14p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) echo "unknown option: $arg" >&2; exit 2 ;;
    esac
done

detect() {
    for prefix in mipsel-elf- mipsel-linux-gnu- mipsel-none-elf-; do
        if command -v "${prefix}gcc" >/dev/null 2>&1; then
            echo "$prefix"
            return 0
        fi
    done
    return 1
}

PREFIX="$(detect)" || PREFIX=""

if [ -z "$PREFIX" ]; then
    cat >&2 <<'MSG'
No MIPS32 little-endian cross compiler found.

Option 1 — Debian/Ubuntu package route (fast, ~200 MB):
    sudo apt-get install gcc-mipsel-linux-gnu binutils-mipsel-linux-gnu
    export CROSS=mipsel-linux-gnu-
    make clean && make CROSS=mipsel-linux-gnu-

Option 2 — bare-metal mipsel-elf (closest to what the vendor SDK used):
    # binutils first, then a gcc configured --without-headers
    wget https://ftp.gnu.org/gnu/binutils/binutils-2.42.tar.xz
    wget https://ftp.gnu.org/gnu/gcc/gcc-13.2.0/gcc-13.2.0.tar.xz
    tar xf binutils-2.42.tar.xz && mkdir -p build-bfd && cd build-bfd
    ../binutils-2.42/configure --target=mipsel-elf --disable-nls \
        --disable-werror --prefix=/opt/mipsel-elf
    make -j"$(nproc)" && sudo make install && cd ..
    tar xf gcc-13.2.0.tar.xz && mkdir -p build-gcc && cd build-gcc
    ../gcc-13.2.0/configure --target=mipsel-elf --prefix=/opt/mipsel-elf \
        --without-headers --with-newlib --disable-nls --disable-shared \
        --disable-threads --disable-libssp --disable-libgomp \
        --enable-languages=c --with-arch=24kec --with-float=soft
    make -j"$(nproc)" all-gcc all-target-libgcc && sudo make install
    export PATH=/opt/mipsel-elf/bin:$PATH
    export CROSS=mipsel-elf-

Note: gcc-mipsel-linux-gnu from apt is also fine — this project links with
-nostdlib, so it never pulls in the Linux user-space startup code.

MSG
    exit 1
fi

CC="${PREFIX}gcc"
printf 'toolchain : %s\n' "$(command -v "$CC")"
printf 'version   : %s\n' "$("$CC" -dumpversion 2>/dev/null || echo unknown)"
printf 'target    : %s\n' "$("$CC" -dumpmachine 2>/dev/null || echo unknown)"

if [ "$PRINT" -eq 1 ]; then
    printf 'export CROSS=%s\n' "$PREFIX"
    exit 0
fi

if [ "$CHECK" -eq 1 ]; then
    tmp="$(mktemp -d)"
    cat > "$tmp/probe.c" <<'PROBE'
/* Exercises the parts of the ABI this firmware depends on: 32-bit pointers,
 * little-endian, soft-float, and 64-bit arithmetic without libgcc helpers. */
#include <stdint.h>
#include <stddef.h>
volatile uint32_t sink32;
volatile uint64_t sink64;
struct probe { char c; int32_t i; uint16_t h; };
int probe_entry(void)
{
    uint64_t a = 0x1234567890ABCDEFull;
    sink64 = a >> 7;
    sink32 = (uint32_t)(sizeof(struct probe) + sizeof(void *));
    return (int)(a & 0xFFu);
}
PROBE
    if "$CC" -EL -march=24kec -mtune=24kec -msoft-float -ffreestanding -nostdlib \
        -fno-builtin -mno-abicalls -fno-pic -G 0 -O2 -Wall -Wextra -Werror -std=c99 \
        -c "$tmp/probe.c" -o "$tmp/probe.o" 2>"$tmp/err"; then
        size="$("${PREFIX}size" "$tmp/probe.o" 2>/dev/null | tail -1)"
        echo "probe     : compiles with the specified flags"
        [ -n "$size" ] && echo "sections  : $size"
    else
        echo "probe     : FAILED to compile" >&2
        cat "$tmp/err" >&2
        rm -rf "$tmp"
        exit 1
    fi
    rm -rf "$tmp"
fi

cat <<MSG

next:
    make CROSS=$PREFIX            # build/ali_m3510c_fw.elf and .bin
    make CROSS=$PREFIX flash      # needs original_dump.bin from your own unit
    make CROSS=$PREFIX ota        # build/FIRMWARE.BIN for USB upgrade

Without a toolchain you can still run the host-side verification:
    make check     # -Wall -Wextra -Werror syntax check of every source
    make test      # database, demux/PSI, IR, USB/OTA, SAT>IP unit tests
    make preview   # render the OSD to build/osd_preview-*.png
MSG
