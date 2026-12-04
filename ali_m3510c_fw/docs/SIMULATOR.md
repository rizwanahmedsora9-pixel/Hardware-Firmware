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
the same 55 KB flat image that goes to the flasher and starts executing at
`0x80000200`, in `boot/crt0.S`, with 32 MiB of DRAM and 4 MiB of erased SPI NOR.

**Modelled:** the CPU (integer MIPS32r2, delay slots, CP0 Count), DRAM, the KSEG0
and KSEG1 aliases, the UART (`0xB8018300`), the SPI flash controller its driver
actually speaks to, the OSD control registers, the IR input pin, and the
watchdog/SoC-identity registers the boot log reads.

**Not modelled:** the demodulator, demux, video decoder, I²C encoder, Ethernet and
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

Buttons send NEC frames: 9 ms lead mark, 4.5 ms space, 32 bits LSB-first, address
and command each followed by their complement. The waveform is driven onto the
emulated IR pin as `(level, 50 µs)` runs, which is exactly the sampling rate
`ir_poll()` uses, so the driver's own decoder — tolerance 25 %, complement check,
repeat handling — turns it into a key. Nothing bypasses it: if the decoder
rejected the frame, the menu would not move.

Keyboard: arrows, Enter, Escape, digits, `m` for menu.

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
disassembling the linked ELF (457 `jal`, zero floating-point instructions). A new
C construct that emits an instruction the decoder does not know will stop the
simulator with a message, not misbehave.
