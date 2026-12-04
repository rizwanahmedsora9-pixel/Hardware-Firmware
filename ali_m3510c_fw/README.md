# ALi M3510C DVB-S2 receiver firmware

Freestanding C99 firmware for a 4 MiB SPI-NOR satellite receiver: DVB-S/S2
front end, DiSEqC, PSI/SI parsing, channel database with A/B banks, OSD,
USB backup and upgrade, and a SAT>IP server. No libc, no heap, no RTOS.

Target: MIPS32 little-endian (`-march=24kec`, soft float), loaded at
`0x80000200`, 4 MiB flash image.

```sh
make llvm                  # LLVM build: build/llvm/ali_m3510c_fw.{elf,bin} + map
make llvm-4mb              # ... plus build/llvm/full_4mb_flash.bin
make verify                # entry point, memory layout, codegen, flash fit

make check                 # every source, host gcc, -Wall -Wextra -Werror
make test                  # 7 host unit suites (db, demux, PSI/SI, IR, int64, USB, SAT>IP)
make preview               # render the OSD to build/osd_preview-*.png

make                       # same firmware with a gcc mipsel toolchain
make ota                   # build/FIRMWARE.BIN for the USB upgrade path
make flash                 # build/full_4mb_flash.bin (requires original_dump.bin)
```

The LLVM build is verified end to end — **26 objects, zero warnings; 54 250-byte
image; entry at `0x80000200`; `.dma_buffers` at `0x81C00000`; 457 `jal`, 0
floating-point instructions**. Details and the five defects the LLVM toolchain
exposed: `docs/BUILD.md`.

## Read this before flashing

The register maps for the flash controller, demodulator, demux, A/V decoder, OSD,
video encoder and IR GPIO are **hypotheses**, not measurements — they are the
hardware specification's addresses, and this project's own dump analysis argues
with at least one of them. Everything is timeout-guarded and fails closed, but
`docs/BRINGUP.md` §1–§2 is the ledger of what is proven versus assumed, and §3
explains why the specification's partition map and the one measured in a real
dump are *not the same*.

`make flash` therefore insists on `original_dump.bin` from your own unit and only
replaces the maincode window. Nothing in this tree will ever write below
`0x020000`; that region is the bootloader and the only thing standing between a
bad flash and a brick.

## Layout

```
boot/crt0.S        _start: no FPU state, .bss zeroed, $gp set, call main, park
linker.ld          KSEG0 RAM at 0x80000200, DMA window at 0x81C00000, 4 MiB regions
os/libc_min.[ch]   memcpy/memset/memcmp/strlen/strcpy/strcmp/snprintf,
                   IEEE CRC32 and MPEG-2 CRC32 (different algorithms, both used)
os/osal.[ch]       12-slot cooperative scheduler, IRQ save/restore, host hooks
drivers/           HAL: SoC id, UART, watchdog, flash, tuner, DiSEqC, demux,
                   A/V decoder, OSD (+ generated 8x16 font), CH455, NEC IR
app/               flash_db (shared data contract), si_parser, sat_tp_scan,
                   fta_filter, channel_editor, epg_eit, parental_lock,
                   usb_db_backup, usb_ota_upgrade, wifi_setup_ui
net/               lwIP glue contract + SAT>IP (SSDP/RTSP/RTP) server
tools/             build_llvm.sh (clang+LLD build), verify_image.py (static
                   checks), pack_fw.py (4 MiB + OTA images), gen_font.py,
                   setup_toolchain.sh
tests/             host unit tests and the OSD preview renderer
docs/BRINGUP.md    verified vs unverified, bench checklist, recovery
```

## What it looks like

Rendered from the real drawing code on a PC (`make preview`), not mock-ups:

| | |
|---|---|
| ![menu](docs/osd-menu.png) | ![banner](docs/osd-banner.png) |
| Main menu, generated 8×16 font | Channel banner with lock, SNR and EPG |

## Design notes worth knowing

* **Two CRCs, on purpose.** The database uses IEEE 802.3 CRC32 (zlib-compatible,
  so a PC tool can reproduce it). PSI/SI sections use the MPEG-2 CRC32
  (`0x04C11DB7`, MSB-first). Mixing them silently rejects good data, so they are
  separate functions with the distinction documented at the declaration.
* **`sizeof(user_database_t)` is ~42 KiB**, checked at compile time against the
  64 KiB bank. Records are packed and use fixed-width types only.
* **The database never repairs itself.** A bank that fails CRC is ignored; the
  other bank wins; if both fail, factory defaults are loaded. The write path is
  erase → program → read back → verify before the sequence number advances.
* **Scans yield between transponders** (`scan_step`), so the remote and OSD keep
  working. A blocking scan loop is the usual reason these boxes look hung.
* **The OSD font is generated**, not hand-drawn: `tools/gen_font.py` rasterises
  DejaVu Sans Mono Bold 13 pt into 8×16 1-bpp via ImageMagick. `make font`
  regenerates it; the committed header is the generator's output.
* **Host portability is a test fixture.** `REG32` resolves to a 4 KiB mock page on
  a desktop build and `hal_flash.c` swaps in a 4 MiB RAM image, which is what
  makes the database, demux and OTA paths testable without a board. It is not a
  simulator and proves nothing about the hardware.

## Status

**Builds and links, verified statically.** clang 22 → ld.lld with the specified
flags produces a 54 250-byte MIPS32r2 image: entry `0x80000200`, `.text` at the
required origin, `.dma_buffers` at `0x81C00000`, zero floating-point instructions,
every jump target in-image, no undefined symbols. `docs/BUILD.md` has the exact
commands and the measured layout.

Working and tested on the host: database, PSI/SI/EIT, demux, DiSEqC framing, NEC
IR, 64-bit runtime helpers, USB backup/upgrade logic, SAT>IP protocol, OSD
rendering. Seven suites, all passing; writing them found a real `running_status`
decode bug and a 64-bit division gap that only shows up when the image is linked.

Not yet done: any register-level verification on hardware, Wi-Fi (no USB host
stack or RT5370 driver in tree), and a full-chip image (needs a dump of your own
unit). See `docs/BRINGUP.md` §7.
