# ALi M3510C DVB-S2 receiver firmware

Freestanding C99 firmware for a 4 MiB SPI-NOR satellite receiver: DVB-S/S2
front end, DiSEqC, PSI/SI parsing, channel database with A/B banks, OSD,
USB backup and upgrade, and a SAT>IP server. No libc, no heap, no RTOS.

Selected target: **ALi M3510C only**. Current firmware profile: MIPS32
little-endian (`-march=24kec`, soft float), loaded at `0x80000200`, 4 MiB flash
image. The exact receiver PCB/revision, silicon ID and peripheral BOM remain
unverified; hardware enablement is gated by the evidence plan below.

```sh
make llvm                  # LLVM build: build/llvm/ali_m3510c_fw.{elf,bin} + map
make llvm-4mb              # ... plus build/llvm/full_4mb_flash.bin
make verify                # entry point, memory layout, codegen, flash fit

make check                 # every source, host gcc, -Wall -Wextra -Werror
make test                  # 11 host unit suites (+ osd, menu, flash_bounds)
make preview               # render the OSD to build/preview-*.{pgm,png}

make                       # same firmware with a gcc mipsel toolchain
make ota                   # build/FIRMWARE.BIN for the USB upgrade path
make flash                 # requires a compatible flat-layout base; rejects NCRC dumps
```

The LLVM build is verified end to end — **28 objects, zero warnings; entry at
`0x80000200`; `.dma_buffers` at `0x81C00000`; 0 floating-point instructions**
(image size varies slightly by Clang version: `154,814` bytes with clang 22.1.8
in the pipeline verification doc, `152,190` bytes with zig cc / clang 20.1.2 in
the Phase 4 audit log). Details and the five defects the LLVM toolchain exposed:
[`docs/BUILD.md`](docs/BUILD.md).

## One command, six gates

```sh
pip install -r requirements-pipeline.txt   # once: ziglang, capstone, unicorn, numpy, pillow
make full          # or ./tools/full_pipeline.sh (auto-unpacks vendor AliSimulator ZIP)
make full LABEL="baseline"                 # tag the numbered build saved in builds/NNNN/
make alisim        # fast edit-C loop: rebuild if changed, repack 4 MiB .abs, run AliSimulator
make alisim KEYS=09,19,44                  # override the hex NEC remote key script
make alisim-sync                           # refresh ../alisimulator/ (latest .abs + all sidecars)
make alisim-gui                            # launch standalone ../alisimulator/ TV GUI (auto-loads latest)
make builds-verify                         # verify SHA-256 of builds/ and standalone ../alisimulator/
```

Every `make full`, `make alisim`, or `make abs` automatically archives the new
4 MiB NCRC `.abs` together with its AliSimulator remote sidecar (`firmware_NNNN.abs.json`
setting `device.irCoding="nec"` and `simulator.irKeyTable`/`irKeyNames` from
`drivers/driver_ir.c`), copies the sidecar into [`../alisimulator/sidecars/`](../alisimulator/sidecars/INDEX.md)
(alongside reusable `ali_m3510c_fw.abs.json` and `repacked.abs.json` `autoMatchFilename`
profiles), and updates the ready-to-run standalone [`../alisimulator/`](../alisimulator/README.md)
folder's `dumps/` directory with all sidecars, `LATEST.txt`, and a real 4 MiB copy of
the latest compiled `.abs` so double-clicking `run_tv.bat` or running `./run_tv.sh` /
`python3 run_tv.py` auto-loads it immediately with working remote keys. SHA-256,
`manifest.json`, and AliSimulator report/UART/display PNGs are saved in each sequential
folder under [`builds/`](builds/README.md) (`0001/firmware_0001.abs`, `0002/firmware_0002.abs`, …)
and indexed in
[`builds/INDEX.md`](builds/INDEX.md).
Pass `ARCHIVE=0` (or `--no-archive`) to skip saving. Set
`ALISIM_SRC=/path/to/AliSimulator_Repacked_Remote_App/src` only if you want to
override the bundled `../vendor/AliSimulator_Repacked_Remote_App_Source.zip`
(otherwise `tools/resolve_alisim.sh` caches it in `build/.alisim/`).

| # | gate | what it establishes |
|---|---|---|
| 1 | `make check` | every source compiles clean, no libc in target code, Python/shell tools valid, packer & repacker self-tests |
| 2 | `make test` | 11 host suites (db, demux, ir, si, int64, libc, usb, sat2ip, osd, menu, flash_bounds) |
| 3 | LLVM build | 0 warnings; entry, layout, codegen and flash fit verified statically + linker guard negative tests |
| 4 | entry points | `_start`, `main`, every cooperative task and HAL entry is really in the image |
| 5 | packaging | OTA container (`FIRMWARE.BIN`), flat 4 MiB image (erased bootloader), + 4 MiB ALi NCRC `.abs` with our maincode |
| 6 | AliSimulator | the `.abs` boots through the vendor boot ROM/bootloader with strict CRC; a NEC script drives MENU/DOWN/UP/OK/EXIT/EXIT; display PNGs, UART logs (`abs-uart.log`), flash and front-panel sidecars are recorded |

See [`../vendor/README.md`](../vendor/README.md) for AliSimulator setup and the
[dated acceptance report](docs/verification/VERIFICATION-PIPELINE-2026-12-05.md)
for hashes, captures, and the NEC remote regression fixed in `drivers/driver_ir.c`.
Run `./tools/full_pipeline.sh --skip-alisim` to build and package without running
AliSimulator.

## Read this before flashing

The register maps for the flash controller, demodulator, demux, A/V decoder, OSD,
front-panel CH455 mailbox (`0xB8070004`) and IR FIFO (`0xB8080004/8`) are **hypotheses**, not measurements — they are the
hardware specification's addresses, and this project's own dump analysis argues
with at least one of them. Everything is timeout-guarded and fails closed, but
`docs/BRINGUP.md` §1–§2 is the ledger of what is proven versus assumed, and §3
explains why the specification's partition map and the one measured in a real
dump are *not the same*.

`make flash` requires a 4 MiB base whose on-flash layout is independently known
to match this tool's flat partition map. `pack_fw.py` refuses ALi NCRC chunked
images: the supplied `../vendor/dump202611220912.abs` has `blcommondata` at `0x020000`,
`commondata` at `0x021000`, and a vendor `maincode` chunk at `0x022000`, so a flat
payload at `0x020000` would overwrite live metadata/data. Preserving the first
128 KiB alone does not make a reflash safe. See `docs/BRINGUP.md` §3; do not write
an image to a receiver until its exact loader/container and recovery path are
reconciled.

The [M3510C master implementation plan](docs/MASTER_IMPLEMENTATION_PLAN.md)
records the selected target profile, current evidence ledger, feature completeness
matrix, phased hardware bring-up, and simulator/HIL acceptance plan.

## Layout

```
boot/crt0.S        _start: no FPU state, .bss zeroed, $gp set, call main, park
linker.ld          KSEG0 RAM at 0x80000200, DMA window at 0x81C00000, 4 MiB regions
os/libc_min.[ch]   memcpy/memset/memcmp/strlen/strcpy/strcmp/snprintf,
                   IEEE CRC32 and MPEG-2 CRC32 (different algorithms, both used)
os/osal.[ch]       12-slot cooperative scheduler, IRQ save/restore, host hooks
drivers/           HAL: SoC id, UART, watchdog, flash, tuner, DiSEqC, demux,
                   A/V decoder, OSD (+ 8x16 font), osd_graphics (widgets/keyboard),
                   CH455 4-digit LED, MMIO + NEC IR
app/               flash_db (shared data contract), si_parser, sat_tp_scan,
                   fta_filter, channel_editor, epg_eit, parental_lock,
                   usb_db_backup, usb_ota_upgrade, wifi_setup_ui, menu_engine
                   (depth-8 UI screen stack, non-blocking scan/ping/Wi-Fi/OTA)
net/               lwIP glue contract + SAT>IP (SSDP/RTSP/RTP) server
tools/             build_llvm.sh, verify_image.py, pack_fw.py, repack_ali_abs.py,
                   alisim_boot.py, alisim_full_check.py, full_pipeline.sh,
                   gen_font.py, symbols.py, setup_toolchain.sh
tests/             11 host unit suites, OTA file validator, linker guard tests, OSD preview
dist/              prebuilt custom payloads: raw ali_m3510c_fw.bin (154,446 B),
                   ALIFW01 FIRMWARE.BIN (154,482 B)
downloads/         prebuilt 4 MiB AliSimulator-tested NCRC image (firmware.abs)
docs/              indexed in docs/README.md (architecture guides, verification/, images/)
```

## What it looks like

Rendered from the real drawing code on a PC (`make preview`), not mock-ups:

| | |
|---|---|
| ![menu](docs/images/osd-menu.png) | ![banner](docs/images/osd-banner.png) |
| Main menu, generated 8×16 font | Channel banner with lock, SNR and EPG |

Earlier aspect-preserving capture of the widened menu (kept as a record of the
first fit implementation):

![AliSimulator menu, aspect-preserving fit](docs/images/alisim-menu-autofit-2026-12-06.png)

The current TV preview stretches **every** 720x576 frame across the full
1280x720 canvas, not only the Main Menu. These headless captures show two
separate firmware screens using the same global scaling path:

| Main Menu | Setup Channel |
|---|---|
| ![Main Menu stretched to preview](docs/images/alisim-menu-full-stretch-2026-12-06.png) | ![Setup Channel stretched to preview](docs/images/alisim-setup-full-stretch-2026-12-06.png) |

Boot splash and no-signal state were checked through the same scaling path:

| Booting | No Signal / No Program Found |
|---|---|
| ![Boot splash stretched to preview](docs/images/alisim-booting-full-stretch-2026-12-06.png) | ![No-signal page stretched to preview](docs/images/alisim-no-signal-full-stretch-2026-12-06.png) |

The no-signal notification remains a centred card on a black live-TV background;
its whole PAL raster is stretched, but the card itself is not a full-screen panel.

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
* **Host portability is a test fixture.** `REG32`/`REG16`/`REG8` resolve to a byte-exact 1 MiB mock window on
  a desktop build and `hal_flash.c` swaps in a 4 MiB RAM image, which is what
  makes the database, demux and OTA paths testable without a board. It is not a
  simulator and proves nothing about the hardware.

## Status

**Builds and links, verified statically.** `tools/build_llvm.sh` (clang → ld.lld)
with the specified MIPS32r2 o32 soft-float flags produces a flat image (`154,190`–`154,814` B
with clang 22.1.8; `152,190` B with clang 20.1.2 in Phase 4): entry `0x80000200`,
`.text` at the required origin, `.dma_buffers` at `0x81C00000`, zero floating-point
instructions, every jump target in-image, no undefined symbols.
[`docs/BUILD.md`](docs/BUILD.md) has the exact commands and the measured layout.

**Runs in AliSimulator.** The packed image boots to the task loop, draws its
banner and menu, and responds to the NEC remote script. AliSimulator reported a
flash-controller warning; these results do not validate physical hardware.
See the [acceptance report](docs/verification/VERIFICATION-PIPELINE-2026-12-05.md).

Working and tested on the host: database, PSI/SI/EIT, demux, DiSEqC framing, NEC
IR, 64-bit runtime helpers, the formatter, USB backup/upgrade logic, SAT>IP
protocol, OSD primitives/widgets, CH455 segments, menu navigation/PIN/confirm,
and flash range/overflow bounds. **Eleven** suites, all passing; writing them found a real
`running_status` decode bug and a 64-bit division gap that only shows up when the
image is linked.

Not yet done: any register-level verification on hardware, Wi-Fi (no USB host
stack or RT5370 driver in tree), and a full-chip image (needs a dump of your own
unit). See `docs/BRINGUP.md` §7.
