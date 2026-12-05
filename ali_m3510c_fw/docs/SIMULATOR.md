# Watching the firmware run

A small MIPS32 interpreter in `sim/` boots the image this repository builds and
shows the receiver's on-screen display, UART log and remote control in a browser.

```sh
make llvm          # or: ./tools/build_llvm.sh
make sim           # serves http://127.0.0.1:8000/sim/ui.html
make sim-check     # the same thing headless: boot, press MENU, save a screenshot
```

![Main menu drawn by the firmware](images/sim-menu.png)

That picture is not an artist's impression. It is the 720×576 ARGB1555 buffer that
`drivers/hal_osd.c` writes at `0x81C00000`, drawn after `osd_commit()` set the
engine enable bit — inside an emulator, from the real binary.

## What runs, and what does not

**Runs:** `build/llvm/ali_m3510c_fw.bin` and nothing else. There is no vendor
firmware, no bootloader, no flash dump and no host-side shortcut: the page loads
the same ~150 KiB flat image that goes to the flasher and starts executing at
`0x80000200`, in `boot/crt0.S`, with 32 MiB of DRAM and 4 MiB of erased SPI NOR.

**Modelled:** the CPU (integer MIPS32r2, delay slots, CP0 Count), DRAM, the KSEG0
and KSEG1 aliases, the UART (`0xB8018300`), the SPI flash controller its driver
actually speaks to, the OSD control registers (`0xB8005000`) and uncached
framebuffer (`0xA1C00000`), the CH455 front-panel LED mailbox (`0xB8070004`,
rendered as a live 4-digit 7-segment SVG in the page), the IR scancode FIFO
(`0xB8080004` status / `0xB8080008` read-to-pop scancode), the NEC IR GPIO input
pin (`0xB802E004` bit 7), and the watchdog/SoC-identity registers the boot log
reads. The SoC MMIO window spans `0xB8000000..0xB80FFFFF` (1 MiB).

**Not modelled:** the demodulator, demux, video decoder, Ethernet and
USB. Those appear in the log as `FAILED (continuing)`, which is the honest answer —
the firmware is written to boot without them, and here they genuinely are not
there. Nothing fancier is pretended: a register the firmware touches that the model
does not know is counted and reported as an *unmodelled address* rather than
silently returning zero.

## Why it is this small

The alternative — wiring up QEMU or extracting a vendor emulator — means pulling in
a machine description for a chip nobody has published a datasheet for, plus a
firmware blob. The image here needs 22 instructions to get from reset to `main()`
and touches about twenty registers, so the whole machine model is ~450 lines and
starts in milliseconds in a browser tab. The instruction decoder refuses anything
the image does not contain (an FPU opcode, a `syscall`, an unimplemented funct)
and halts with the PC and the encoding, because a bring-up harness that guesses is
worse than one that stops.

## Telling time

The firmware's only clock is CP0 Count, and `hal_delay_ms()` busy-waits on it. A
3-second banner hold is therefore ~900 million instructions of reading one register
— correct, and unbearable to watch. The interpreter watches for windows in which
at least 5 % of instructions are `mfc0 $9`, which only happens inside such a wait,
and advances Count faster while that lasts. The multiplier ramps up and decays
slowly, so it engages within a few hundred instructions of entering a delay and
lets go as soon as real work resumes. It is a heuristic, it is visible in the
machine panel, and it never changes what the firmware computes — only how fast the
clock it is polling moves.

## The remote

By default buttons push the key's scancode into the hardware FIFO at
`0xB8080004/8`; `ir_poll()` reads status bit 0 and pops the scancode, exactly as
on the target. The five spec-verified scancodes are outlined in green in the UI:
`0x09` MENU, `0x40` UP, `0x19` DOWN, `0x44` OK, `0x45` EXIT. Every other button
uses a starting-hypothesis scancode from `drivers/driver_ir.c`.

The NEC waveform generator (`machine.queueNecFrame()`: 9 ms lead mark, 4.5 ms
space, 32 bits LSB-first with complements, sampled at 50 µs) is still available
for boards built with `EXTRA_CFLAGS="-DIR_DEFAULT_BACKEND=2"`; headless runs pass
`--nec` to exercise that decoder end to end.

Keyboard: arrows, Enter = OK, Escape/Backspace = EXIT, digits, `m`/Space = MENU.

## Headless smoke test (`make sim-check`)

`make sim-check` runs three boots and checks both OSD frame commits and the CH455
front-panel LED at each stage:

1. `--keys "" --expect-led "----"` — Stage 1 boot splash → Stage 2 empty-box
   `"No Signal / No Program Found"` card with LED `"----"`.
2. `--keys 09 --expect-led "MENU"` — Stage 3 Main Menu overlay with LED `"MENU"`.
3. `--keys 09,19,40,44,45,45 --expect-led "----"` — Stage 4 Installation open,
   EXIT back to Main Menu, EXIT back to TV.

Useful `sim/run.mjs` flags:
- `--shot-dir build/shots` — save a PNG after boot and after every key.
- `--splash-png build/splash.png [--splash-frame 7]` — capture a mid-boot Stage 1 frame.
- `--expect-led TEXT` — exit 5 unless the CH455 segments decode to `TEXT`.
- `--post-insns N` — run N extra instructions after the last key, then finish the
  in-flight redraw before saving (used to capture a mid-sweep blind scan).
- `--nec` — inject NEC GPIO waveforms instead of MMIO FIFO entries. Requires an
  image built with the GPIO decoder enabled (`EXTRA_CFLAGS="-DIR_DEFAULT_BACKEND=2"
  ./tools/build_llvm.sh`); against the default MMIO-only image the key is correctly
  never consumed and the run exits 4.
- Exit 4 means an injected key was never consumed by the firmware's `task_ir`.

## What it has already caught

Two real firmware defects, both committed before this existed:

1. **A boot hang.** `hal_millis()` added `delta / COUNT_PER_MS` once per call and
   threw away the remainder. `hal_delay_ms()` polls it every few dozen counts, so
   every poll contributed zero milliseconds and the timeout never expired — the
   first `hal_delay_ms(10)` in `tuner_init()` spun forever. On hardware the same
   thing happens; a bench would have shown a dead box at the boot logo. Fixed by
   carrying the remainder in `s_frac`.
2. **A broken format flag.** `[init] %-14s display` printed the format text
   itself, because the minimal `vsnprintf` implemented `0` and width but not `-`.
   Fixed, and pinned by `tests/host_test_libc.c` — which then immediately found a
   second bug in the fix: `%04d` of −42 produced `0-42` instead of `-042`.

Neither would have been caught by `make check` or by any of the host test suites:
one needs the real clock, the other needs the real boot log.

## Limits — read this before believing anything

The simulator proves that **this compiler output** runs as intended against **this
machine model**. It does not prove the machine model is right. Every register map
in the tree is still a hypothesis, and `docs/BRINGUP.md` §2 says which ones; the
emulator encodes the same assumptions the firmware does, so a wrong base address
will be wrong in both places and look perfectly fine here. The bench checklist in
§4 is unchanged and still what decides.

The second limit is the CPU: it implements what the image contains, verified by
disassembling the linked ELF (1399 `jal`, zero floating-point instructions). A new
C construct that emits an instruction the decoder does not know will stop the
simulator with a message, not misbehave.


## GMA layer 0 (2026-12-05)

The firmware draws through the C3503 GMA layer-0 head (`0xB8006300/6304`), not the
retired `0xB8005000` placeholder block. `sim/machine.js` models those registers and
parses the head chain with the vendor emulator's rule (signature `0xAA`, word 7 =
bitmap), re-reading it on every commit because the firmware fills the head before
arming the layer. `machine.displayHead` reports what the display engine saw
(signature, format, size, bitmap address). Keeping this in step matters: for a day
the model still answered the old block, counted zero frames, and `make sim-check`
failed with "never drew" while the image itself was fine.
