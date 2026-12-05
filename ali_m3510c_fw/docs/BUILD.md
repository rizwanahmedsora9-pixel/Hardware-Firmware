# Building with LLVM — what was run, and what it proved

The tree builds with LLVM: **clang 22.1.8 → ld.lld → llvm-objcopy**, producing a
flat MIPS32 little-endian image that starts at `0x80000200`.

```sh
pip install ziglang          # ships clang + LLD + objcopy in one binary
make llvm                    # -> build/llvm/ali_m3510c_fw.{elf,bin} + fw.map
make llvm-4mb                # ... plus build/llvm/full_4mb_flash.bin
make verify                  # static checks on the ELF
```

A system LLVM works too:

```sh
export CLANG=clang-19 OBJCOPY=llvm-objcopy     # ld.lld on PATH
./tools/build_llvm.sh
```

## The commands that actually ran

```sh
# per translation unit
clang --target=mipsel-unknown-none-elf -march=mips32r2 \
      -msoft-float -ffreestanding -nostdlib -fno-builtin \
      -mno-abicalls -fno-pic -G 0 -mno-gpopt \
      -fno-unwind-tables -fno-asynchronous-unwind-tables \
      -O2 -std=c99 -Wall -Wextra -Werror \
      -I. -Ios -Idrivers -Iapp -Inet -DFW_BUILD_DATE='"2026-12-04"' \
      -ffunction-sections -fdata-sections -c <src>.c -o <obj>.o

# entry stub
clang --target=mipsel-unknown-none-elf -march=mips32r2 -msoft-float \
      -mno-abicalls -fno-pic -G 0 -mno-gpopt -I. -c boot/crt0.S -o crt0.o

# link
clang --target=mipsel-unknown-none-elf -nostdlib -fuse-ld=lld \
      -Wl,-T,linker.ld -Wl,--gc-sections -Wl,-e,_start -Wl,--build-id=none \
      -Wl,--print-map -o build/llvm/ali_m3510c_fw.elf <objects> > build/llvm/fw.map

# extract
llvm-objcopy -O binary build/llvm/ali_m3510c_fw.elf build/llvm/ali_m3510c_fw.bin
```

### Triple

The requested `--target=mipsel-unknown-none-elf` is the LLVM spelling. In this
environment the driver is `zig cc`, which parses its own target grammar and
rejects `-elf` suffixes, so the same machine is requested as
`--target=mipsel-freestanding`. `zig cc -###` confirms what reaches cc1:

```
-triple mipsel-unknown-unknown-eabi  -target-cpu mips32r2  -target-abi o32
-target-feature +soft-float  -target-feature +noabicalls  -mllvm -mips-ssection-threshold=0
```

That is the same freestanding MIPS32r2/LE/o32 target, soft-float, no abicalls.
The script picks the spelling per driver: `mipsel-unknown-none-elf` for a stock
`clang` (where it is accepted verbatim), `mipsel-freestanding` for the zig driver.
Override with `TARGET=…` if your driver disagrees with both.

Board-specific overrides can be passed without editing tracked sources via
`EXTRA_CFLAGS`, e.g. `EXTRA_CFLAGS="-DIR_DEFAULT_BACKEND=2 -DCH455_LEFTMOST_DIG=0" ./tools/build_llvm.sh`
(NEC GPIO fallback IR + reversed front-panel digit wiring). The script recompiles
every translation unit on each run, so flag changes never leave stale objects.

## Five things the LLVM build forced to be fixed

Each one was a real defect, not a toolchain quirk to work around:

| Symptom | Cause | Fix |
|---|---|---|
| `error: cannot use small-data accesses for '-mabicalls'` | clang enables `-mgpopt` by default and then contradicts it | `-mno-gpopt`. With `-G 0` there is no small data at all, so nothing is lost — and `$gp`-relative access would have broken the flat, MMU-less image anyway. |
| `error: expansion of date or time macro is not reproducible` | `__DATE__` in `main.c` under `-Wdate-time` + `-Werror` | `FW_BUILD_DATE` is a build input (`-DFW_BUILD_DATE=…`), so builds are reproducible and the driver still shows the date. |
| `error: initializer-string for character array is too long` | the on-screen keyboard table was `char[12]` initialised with 12-character strings, so no NUL — legal in C, tolerated by gcc, caught by clang 22 | explicit character lists. |
| `ld.lld: warning: cannot find entry symbol __start` | the driver injects `-e __start`, which overrides `ENTRY(_start)` in the script; with `--gc-sections` the whole image was then dropped | `-Wl,-e,_start`. |
| `error: undefined symbol: __udivdi3` | MIPS32 has no 64-bit divide; `-nostdlib` means no libgcc/compiler-rt | `os/int64_math.c`: `__udivdi3/__umoddi3/__divdi3/__moddi3/__udivmoddi4`, `__ashldi3/__lshrdi3/__ashrdi3`, `__ucmpdi2/__cmpdi2`, each verified against native 64-bit arithmetic (`make test`, suite `int64`). |

Two smaller ones: `-fno-unwind-tables` (the driver adds `-funwind-tables=2`, which
put `.pdr`/`.eh_frame` in the image), and `.got` is discarded in `linker.ld` so a
future PIC slip becomes a link error instead of a stale pointer.

## Result — measured, not estimated

```
toolchain : zig cc (clang version 22.1.8)
compiled  : 28 objects, zero warnings
linked    : build/llvm/ali_m3510c_fw.elf   (map: build/llvm/fw.map)

  .text              0x80000200   134496 bytes      <- required origin
  .rodata            0x80020F60    19592 bytes
  .data              0x80025BF0       94 bytes
  .bss               0x80025C50   163936 bytes
  .dma_buffers       0x81C00000   894976 bytes      <- OSD framebuffer first

image     : 154190 bytes (4.2% of the 3568 KiB maincode partition)
```

`tools/verify_image.py` checks the image statically and all of it passes:

```
· symbols: fully resolved (1088 entries)
· _bss 0x80025C50..0x8004DCB0 (40984 words, zeroed by _start)
· first insn: mtc0 $zero, $t4, 0        (cp0 $12 = status, capstone's alias)
· 1399 jal, 0 fp insns
· loadable image 154190 bytes (4% of the maincode partition)
✓ ali_m3510c_fw.elf: entry, layout, codegen and fit all as specified
```

That covers: ELF32/LE/EXEC/MIPS with entry `0x80000200`; `.text` at the required
origin; `.dma_buffers` at `0x81C00000` (so the OSD framebuffer really is where the
display engine expects it); **no floating-point instructions**, which is what
`-msoft-float` has to mean on a core with no FPU; every branch and jump target
inside the loaded image; no undefined symbols; no unwind/ABI-flags/note sections;
and the image fits its partition.

The flat binary starts with `40806000` — `mtc0 $zero, $12` — followed by
`lui $sp, 0x81C0; addiu $sp, $sp, -16`, i.e. a stack at `0x81BFFFF0` growing down
out of the DMA window. That is `boot/crt0.S` doing exactly what it says.

`--4mb` additionally packs a full 4 MiB image: maincode at `0x020000`, bootloader
region left erased and reported as such, user banks untouched.

## What this does not prove

The compiler is real, the linker script is honoured, and the code is verifiably
MIPS32r2 with no FPU use. None of that says anything about the **hardware**: every
register map in the tree is still a hypothesis (`docs/BRINGUP.md` §2), the image
has not been executed on a receiver, and the register-level behaviour of the
demodulator, demux and OSD blocks remains unknown until the bench checklist in §4
is walked. A clean build is a prerequisite, not evidence.
