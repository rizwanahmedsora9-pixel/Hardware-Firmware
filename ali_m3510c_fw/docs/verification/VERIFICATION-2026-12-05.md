# Firmware ↔ simulator check — 2026-12-05

![Stage 3 main menu, drawn by the firmware in the simulator](../images/sim-2026-12-05-main-menu.png)

Branch `arena/2223f185-hardware-firmware`, base commit `751d5e0`.
Toolchain: zig cc 22.1.8 (clang/LLD) via `tools/build_llvm.sh`; Node 22.22.3; Python 3.11.2; gcc 12.

## Commands and results (all re-run in this session)

| Step | Command | Result |
|---|---|---|
| Host syntax/ABI gate | `make check` | PASS — sources clean, no libc headers in target sources, tools compile, `pack_fw.py --selftest` PASS |
| Host suites ×10 | `make test` | PASS — `db demux ir si int64 libc usb sat2ip osd menu`, 0 failures |
| Cross build | `./tools/build_llvm.sh` | PASS — 28 objects, zero warnings, image 154,190 bytes (4.2 % of 3568 KiB partition) |
| Static verify | `make verify` | PASS — entry `0x80000200`, 1399 `jal`, 0 FP insns, 1088 symbols resolved, `.dma_buffers` at `0x81C00000`, fits maincode |
| Headless boot ×3 | `make sim-check` | PASS — LED `----` after boot, `MENU` on MENU, back to `----` after Install→EXIT→EXIT |
| OSD preview | `make preview` | PASS — 6 frames rendered to `build/preview-*.pgm` |
| Flash packaging | `make llvm-4mb` | PASS — `full_4mb_flash.bin` 4,194,304 bytes, maincode 151,572 bytes used, CRC32 `0x423633F2` |
| OTA packaging | `make ota` | **Blocked** — `mipsel-elf-gcc` not installed in this sandbox (vendor-gcc path); LLVM path packages fine |

## Extra checks done by hand (not in the Makefile)

- **Instruction coverage.** Disassembled all 33,624 `.text` instructions (capstone): 67 mnemonics,
  56 distinct opcode/funct encodings. Feeding every distinct encoding through `sim/cpu.js` produced
  **0 halts** — the interpreter covers 100 % of what the compiler actually emitted (including
  `lwl/lwr/swl/swr`, `ext`, `seb/seh/wsbh`, `movz/movn`, `mul`, `madd`, `teq`, `mfc0`).
- **Unaligned access semantics.** Wrote an assembly test, assembled it with the same toolchain,
  and ran it on the emulator: `lwl/lwr` and `swl/swr` are **correct for all 4 offsets × 8 random
  trials (64/64)**. (An earlier 6/64 reading was a bug in my own harness that compared against the
  *aligned* word; corrected.)
- **Navigation matrix** (headless, exit code 0 = pass): boot-only, MENU, Install→EXIT→EXIT,
  Setup Channel, Network Tools, USB submenu, unknown scancode `0x7f` (ignored, no crash),
  30-press key spam (menu stack survives, returns to TV).
- **ASan + UBSan.** Rebuilt all 10 host suites with `-fsanitize=address,undefined`: **10/10 clean**
  (no memory errors, no undefined behaviour reported in the code paths the suites reach).
- **Idle soak.** 150 M instructions with no keys: no fault, LED stable at `----`, OSD frame count
  stable at 10 (no spurious redraws), only 752 MMIO reads / 755 writes (polling loop is quiet).

## One finding

`node sim/run.mjs --nec --keys 09` exits **4** ("key never consumed") against the default image.
This is *expected*, not a defect: the default backend is MMIO FIFO (`IR_BACKEND_MMIO`), so GPIO
waveforms are not listened to. Rebuilt with `EXTRA_CFLAGS="-DIR_DEFAULT_BACKEND=2"` and the same
run passes (`0x09 -> MENU`, LED `MENU`), so the NEC decoder and the simulator's waveform generator
agree. `docs/SIMULATOR.md` documents `--nec` as one end-to-end path; worth stating in the doc that it
needs the BOTH/NEC build, which the doc does say but the flag list alone does not.

## What this proves and what it does not

`[verified]` The produced image boots on the modelled MIPS32r2 core, runs to its cooperative task
loop (70 M instructions, firmware time 1616 ms), draws all four UI stages, drives the CH455 LED,
and consumes remote keys over the MMIO FIFO — no CPU fault, no unmodelled instruction.

`[speculative]` It says nothing about silicon: demod/Demux/AV/Ethernet/USB are unmodelled and log
`FAILED (continuing)`; every register address in the drivers is a shared hypothesis with the
emulator, so a wrong base address looks identical in both. `docs/BRINGUP.md` §2/§4 bench checklist
is still the deciding evidence.

## Captured frames

All five were produced by the firmware itself (`node sim/run.mjs`), not mocked up:

- `../images/sim-2026-12-05-splash.png` — Stage 1 boot splash, 98 %, "Starting network & SAT>IP services…"
- `../images/sim-2026-12-05-no-signal.png` — Stage 2 empty channel database, "No Signal / No Program Found"
- `../images/sim-2026-12-05-main-menu.png` — Stage 3 Main Menu overlay
- `../images/sim-2026-12-05-installation.png` — Stage 4 Installation sub-menu
- `../images/sim-2026-12-05-sat-search.png` — Satellite Search (Paksat 1R 38.0E, Blind Scan)

