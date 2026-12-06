# Booting the firmware in the real ALi emulator (AliSimulator, C3503 model)

`docs/verification/VERIFICATION-2026-12-05.md` covers the in-repo JS simulator (`sim/`). This file
covers a second, independent run against **AliSimulator** — the full ALi SoC emulator
shipped in `vendor/AliSimulator_Repacked_Remote_App_Source.zip` (Unicorn MIPS32 core, the real
register map, the M6303 IR controller, the 16550 UART, GMA display, SPI flash).

Date: 2026-12-05. Image: `build/llvm/ali_m3510c_fw.bin` (LLVM, 154,190 bytes).

## How it was booted

The emulator boots *flash dumps*: its `chips/c3503.py` runs the board's boot ROM
(flash `0x800..0x5FE00` → SRAM `0x1FE00000`, entry `0x9FE00800`). Our tree produces a
flat maincode payload (`objcopy -O binary`), not a full dump, so the harness replays the
one step the missing bootloader would do: copy the payload to `0x80000200` and jump
there. Nothing else is stubbed — CPU, RAM, MMIO, UART, timers and IR are the emulator's.

Script: `/tmp/alisim_run/boot3.py` (scratch, outside the repo).

## Result

`[verified]` With two register-map fixes (below) the image runs **9–10 M instructions in
~5 s** and reaches its idle task loop on the modelled C3503:

```
[soc] chip id 0x3503 rev 0  straps 0x00000000  cpu 594 MHz
=== AMS NETWORKS DVB-S2 receiver, firmware 1.1.0 (2026-12-05) ===
[init] front-led      queued (MMIO mailbox, no ACK)
[osd] 720x576 ARGB1555 fb uncached 0xA1C00000 dma 0x01C00000
[init] display        ok
[flash] JEDEC read failed (0x00000000) — controller mapping unverified
[init] flash          FAILED (continuing)
[init] database       ok
[init] remote         ok
[init] tuner          ok        [init] diseqc  ok
[init] demux          ok        [init] decoder ok
[init] network        FAILED (continuing)
[init] sat2ip         ok
[boot] init complete, no channels - awaiting MENU / scan
```

The framebuffer at `0x81C00000` holds the "No Signal / No Program Found" screen the
firmware drew (117,638 of 414,720 pixels opaque) — see
`docs/images/alisim-real-c3503-boot.png`.

## The defects this found — all four now FIXED in the tree

These were real register-map errors, not emulator quirks. All four are fixed
(firmware 1.1.0, this commit) and pinned by `tests/host_test_ir.c`:

1. **UART status register offset.** `drivers/hal_ali3510c.h` reads `UART0_STAT` at
   `0xB8018304` as a word. The console UART is a 16550 whose Line Status Register is
   `0xB8018305` (`0x60` = THRE|TEMT). At `+4` the firmware read `0x00` forever, so
   `hal_putc()` exhausted its 200,000-iteration bound and set `s_console_ok = 0` — the
   console then went permanently silent. Fix: `+0x05` and a **byte** access (`REG8`); a
   word read at `+5` is unaligned and traps on this core.
2. **IR receiver base/offsets.** `drivers/driver_ir.h` used `0xB8080004` (status) and
   `0xB8080008` (scancode). The M6303 IRC is the block at `0xB8018100`: FIFO byte count
   at `+0x101`, run-length data at `+0x108`, interrupt status `+0x107` (write-1-to-clear),
   IER `+0x106`. Fix: rebase and use byte reads.

3. **The IRC was never switched on.** `IRCCFG` (`0xB8018100`) bit 7 enables the
   receiver; without it the controller accepts nothing. Init now writes `0x83`
   (run, work clock /8 → the 8 µs tick the run lengths are counted in).
4. **The IRC does not hand out scancodes.** Its FIFO carries run-length-coded
   samples, so the old "read a byte, look it up in a table" path could never
   decode anything even at the right address. `poll_mmio()` now reassembles the
   runs and feeds the same NEC edge decoder the GPIO fallback uses.

All four had passed the JS simulator, because `sim/machine.js` shared the same
assumptions (`R_UART_STAT = 0x18304`, `R_IR_DATA = 0x2e004`) and answered every
register as a 32-bit word. That is exactly the failure mode `docs/BRINGUP.md` §2
warns about: firmware and emulator agreeing on a wrong address. The JS machine
model now implements the same registers, byte accesses included, and refuses to
deliver a frame while `IRCCFG` bit 7 is clear — so it enforces the contract it
previously ignored.

## Verified end to end on the real model

With those fixes, in AliSimulator:

```
boot: True  10,000,000 insns, 5.0s
  key 09: sent=(0, 9)  -> [key] scancode 0x09 -> MENU   (261,627 opaque px)
  key 19: sent=(0, 25) -> [key] scancode 0x19 -> DOWN
```

The Main Menu in `docs/images/alisim-real-c3503-menu.png` was drawn by the
firmware and opened by a NEC frame travelling through the emulated M6303
receiver — no shortcuts, no patched emulator.

Reproduce with `ALISIM_SRC=<zip>/src python3 tools/alisim_boot.py \
build/llvm/ali_m3510c_fw.bin shots 09,19,40` (harness in `tools/alisim_boot.py`).

## Not yet exercised there

- `sim.press_key()` (the name-based API) still cannot be used: it fingerprints the vendor's
  key table, which this firmware does not have. Frames are sent with `ir_send_nec` instead.
- Flash: JEDEC read fails — our `SPI_CTRL_BASE` is `0xB8000098`, the emulator's
  controller answers elsewhere. Expected (`BRINGUP.md` §2 row 1, "conflicting").
- The display-engine capture (`capture_screen`) returns a 720x1280 GMA composite because
  our OSD is a plain framebuffer the GMA model does not own; the framebuffer dump above is
  the honest source for our own picture.
