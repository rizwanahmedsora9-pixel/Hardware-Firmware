# Full pipeline re-run and AliSimulator acceptance — 2026-12-05

Branch `arena/c58b1cbb-hardware-firmware`, base `443b27a`.
Toolchain: zig cc 22.1.8 (clang + LLD) · Node 22.22.3 · Python 3.11.2 · gcc 12.2 ·
AliSimulator from `vendor/AliSimulator_Repacked_Remote_App_Source.zip` (Unicorn 2.1.4,
capstone 5.0.7, numpy 2.4.6).

Everything below was **re-run from a clean `build/`** in this session with
`./tools/full_pipeline.sh`. Nothing is quoted from an earlier run.

```sh
export ALISIM_SRC=<bundle>/src
./tools/full_pipeline.sh            # or: make full
```

## 1. Summary

| # | Stage | Command | Result |
|---|---|---|---|
| 1 | Host check | `make check` | PASS — sources clean, no libc in target code, tools compile, packer self-tests |
| 2 | Host suites ×10 | `make test` | PASS — `db demux ir si int64 libc usb sat2ip osd menu`, 0 failures |
| 3 | Cross build | `tools/build_llvm.sh` | PASS — 28 objects, 0 warnings, image **154,814 bytes**, entry `0x80000200`, `.dma_buffers` `0x81C00000`, 1,405 `jal`, 0 FP insns |
| 4 | Entry points | `tools/symbols.py` | PASS — `_start main task_ir task_demux task_ui osal_run ir_poll ir_init osd_init osd_commit flash_init flash_selftest db_init db_save menu_engine_init sat2ip_init ota_check` all defined (869 symbols) |
| 5 | In-repo simulator | `make sim-check` | PASS — boot, `----` LED, MENU, sub-menu, EXIT back to TV |
| 6 | Packaging | `pack_fw.py`, `repack_ali_abs.py` | PASS — `FIRMWARE.BIN` (ALIFW01, 154,850 B), `full_4mb_flash.bin`, `ali_m3510c_fw.abs` (4,194,304 B, maincode LZMA 154,826 → 57,129 B, ALi CRC-32/MPEG-2 `0x8EACD0D8`) |
| 7 | AliSimulator | `tools/alisim_full_check.py` | PASS — 7/7 stages, 6/6 NEC keys, display/UART sidecars OK |

Artefacts and their hashes (SHA-256):

```
build/llvm/ali_m3510c_fw.bin  154,814 B  36414747d098244c31e9c3fdf09b84d67b08ab28312c39c32c9ef4d078c6a10a
build/FIRMWARE.BIN            154,850 B  a97a338c1788d9b039e8a9dc7ef5e1641fdc4eb09a782df33bde5a8f9fdd0ecc
build/ali_m3510c_fw.abs     4,194,304 B  e235897023464fef6d77d3a9db79e95187b76ae0df725a4e8a35aef891adc23e
```

## 2. AliSimulator stage, in detail

`[verified]` The packed `.abs` boots through the emulator's **own** boot ROM and
bootloader — no harness copy, no harness jump — with maincode CRC checking kept
strict (`keep_main_crc = True`):

```
[PASS] entry-points (ELF)     e_entry=0x80000200 _start=0x80000200 main=0x80000250 first insn=0x40806000
[PASS] .abs native boot       family=C3503 variant=0xC000 crc_strict=True insns=20,000,000
[PASS] flash -> maincode entry bootloader decompressed 1 chunk; load address 0x80000200
[PASS] packed payload identity maincode -> 154,826 B; starts with the 154,814 B build (byte-identical)
[PASS] flat boot (load-address) payload 154,814 B at 0x80000200
[PASS] remote script (.abs)    6/6 NEC keys consumed
[PASS] no CPU fault (.abs)     PC=0x80003D74 at the end of the run
```

Key evidence for *entry* is the bootloader's own LZMA decode: it decompressed the
single maincode chunk and transferred control to `0x80000200`. The payload identity
check decompresses the shipped `.abs` again, independently of the emulator, and
compares against the built `.bin`.

### Remote script (NEC frames into the modelled M6303 receiver)

| key | NEC cmd | firmware log | framebuffer |
|---|---|---|---|
| MENU | `0x09` | `[key] scancode 0x09 -> MENU` | 261,627 px |
| DOWN | `0x19` | `[key] scancode 0x19 -> DOWN` | 261,627 px |
| UP | `0x40` | `[key] scancode 0x40 -> UP` | 261,627 px |
| OK | `0x44` | `[key] scancode 0x44 -> OK` | 261,627 px |
| EXIT | `0x45` | `[key] scancode 0x45 -> EXIT` | 261,627 px |
| EXIT | `0x45` | `[key] scancode 0x45 -> EXIT` | 117,638 px (back to TV) |

The picture is taken from the **display-engine capture**, not from a scratch
buffer: 117,638 / 261,627 non-black pixels match the framebuffer opaque-pixel
counts exactly in every frame.

| | | |
|---|---|---|
| ![boot](../images/alisim-full-boot.png) | ![main menu](../images/alisim-full-menu.png) | ![installation](../images/alisim-full-installation.png) |
| boot: "No Signal / No Program Found" | Stage 3 Main Menu | Stage 4 Installation |
| ![back to TV](../images/alisim-full-tv-tail.png) | | |
| EXIT ×2 → TV, splash banner redrawn | | |

### Sidecars (auxiliary probes)

| sidecar | state | what it read |
|---|---|---|
| display | **OK** | framebuffer 117,638 px opaque == display-engine capture 117,638 px non-black |
| uart | **OK** | 819 chars, `=== AMS NETWORKS … ===` banner present |
| flash | **WARN** | JEDEC read fails against `0xB8000098`; 11 `[init]` lines, 2 continuing after a failure (flash, network). The controller base is still a public hypothesis — `docs/BRINGUP.md` §2 |
| front panel | **WARN** | no CH455/7-segment model in this emulator; the in-repo simulator reports `LED "----"`/`"MENU"` from the same 10-segment encoding |

A sidecar can never turn a failure into a pass: `WARN` is a limitation of the
peripheral model, `FAIL` (a probe that did not run) fails the run.

## 3. Defects found and fixed in this run

### 3.1 In-repo simulator out of sync with the OSD path (regression)

`[verified]` `make sim-check` failed with exit 3 ("never drew"). Cause: the
firmware's OSD path moved to the C3503 GMA layer-0 registers (`0xB8006300/6304`),
but `sim/machine.js` still modelled the retired `0xB8005000` placeholder block, so
it counted zero frames.

Fix: the machine model now implements the GMA layer-0 control/head registers,
parses the head chain with the same rule as the vendor emulator
(`gma_capture.parse_head`: signature `0xAA`, word 7 = bitmap), and re-reads the
head on every commit (the firmware fills the head *before* arming the layer).
`displayHead` exposes what the display engine saw. `make sim-check` passes.

### 3.2 Remote dead after the first key in AliSimulator (real firmware bug)

`[verified]` Symptom: MENU (`0x09`) and DOWN (`0x19`) were consumed, then UP, OK and
EXIT were silently dropped (0x40/0x44/0x45). Instrumenting the firmware's own
`static` state through its ELF symbols showed:

```
after 0x09: ok=2 bad=0  state=ST_END  bits=32  rlc_active=0
after 0x19: ok=4 bad=32 state=ST_END  bits=32  rlc_active=1 left=70  <- stuck
```

Cause: `ir_feed_edge()` left the NEC decoder in `ST_END` after a complete frame and
only accepted a new frame from `ST_IDLE`. The M6303 FIFO delivers **no
inter-frame idle run** between two frames, so every later frame was decoded while
in `ST_END` and discarded — the "first key works, then the remote is dead" failure
mode. The old unit tests always queued a trailing 20 ms idle, so they could not
see it.

Fix (two parts, both in `drivers/driver_ir.c`):

1. The RLC reassembly now respects the FIFO's actual contract — **each byte is one
   run**, only continued when the previous byte hit the 127-tick ceiling. A
   mark→space transition is one edge, not a 9.56 ms "bit".
2. `ST_END` also accepts a lead-length mark, so back-to-back frames decode.

Regression test: `tests/host_test_ir.c::test_back_to_back_frames` queues five
frames with no inter-frame idle and asserts all five keys arrive with `s_bad == 0`
(and that the idle-separated path still works). Verified falsifiable: reverting
the `ST_END` fix makes it fail (7 assertions), restoring it makes it pass.

## 4. What this proves — and what it does not

`[verified]` The shipped 4 MiB container is structurally sound (NCRC chain, maincode
CRC, LZMA round-trip), the payload inside it is byte-identical to the build, the
vendor bootloader decompresses it and jumps to `0x80000200`, the image runs its
own `_start` and cooperatively scheduled tasks on the modelled MIPS32r2 core,
drives the modelled M6303 IR receiver, and draws through the C3503 GMA path to a
picture the emulator's display capture agrees with.

`[speculative]` Nothing here says the picture, the flash controller
(`0xB8000098`), the tuner/demux/AV/USB/Ethernet blocks, or the CH455 mailbox are
correct on real silicon: every address is shared between the firmware and the
model, and two of the documented register-map defects (UART LSR, IR base) were
found only because a *different* emulator disagreed. `docs/BRINGUP.md` §1–§4 is
still the deciding evidence. Do not write this `.abs` to a receiver: it is a
simulator/research image built on a dump whose partition semantics are not
reconciled with the flat map.
