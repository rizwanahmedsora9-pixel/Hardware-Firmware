# Bring-up guide — what is known, what is assumed, how to find out

This firmware was written from three inputs: a real 4 MiB H27 dump, a vendor ALi
MIPS SDK, and the hardware specification for this project. They do not agree on
everything, and pretending they do is how a board gets bricked. This file is the
honest ledger.

Read §1 and §2 before you flash anything. §7 lists what will *not* work yet.

---

## 1. Verified — evidence exists for these

| Fact | Evidence |
|---|---|
| MIPS32, little-endian, o32 ABI | 96.5 % of the dump's words are valid LE instructions; 855 stack prologues, 511 `jr $ra` epilogues |
| Supplied C3503C vendor maincode executes at `0x80000200` in AliSimulator | Guest instruction hook and decompression record in `report2.zip`; this project's image is also linked there. `0x81000000` was a separate earlier static inference and is not the observed maincode entry for this run. |
| SoC base `0xB8000000` | vendor SDK `ALI_SOC_BASE`, and the bootloader's chip-ID read |
| Chip ID = `REG32(0xB8000000) >> 16`, rev = low byte | same read pattern appears 113 times in the SDK |
| Bootloader probes **0x3505, 0x3503, 0x3603, 0x3701, 0x3821** | runtime scan in the dump; the die is a strap fact, not a file fact |
| Console UART at `0xB8018300` | SDK + published ALi M3801 work; the loader leaves it at 115200 **8E1** |
| Watchdog `+0x18500` / `+0x18504` (`0xFFFFF000` then `0x67`) | vendor loader shutdown/reset idiom |
| Reset latch `+0x74` (bit 18 flash type, bit 30 reboot) | SDK register table |
| Clock straps `+0x70[10:8]` / `+0x70[7:9]` | SDK clock table: 594/450/396/550 MHz selectable |
| Storage: 4 MiB SPI NOR, `NCRC` block table | `NCRC` at offset 12, `HEAD` at `0x258`, ids verified against the dump |
| DVB-S/S2, DiSEqC 1.0/1.1, 22 kHz band select | receiver model documentation and the tuner's behaviour |

The chip-ID probe list matters: **`0x3510` is not among the five IDs the stock
bootloader looks for.** "ALi3510C" is a board/software label
(`HW102.02.xxx`), not a die identifier. Anything in this tree that calls the part
an M3510C is repeating the specification, not a measurement. `hal_soc_chip_id()`
prints the truth at boot; trust the boot log over the name.

## 2. Unverified — placeholders that must be confirmed on a bench

Every item below compiles, is timeout-guarded, and fails *closed*: a wrong mapping
produces "no lock", "no signal" or "device absent", never a hang and never a
half-written partition.

| Block | Address used here | Status | How to confirm |
|---|---|---|---|
| SPI controller | `0xB8000098..0xA4` | **conflicting** | The SDK reads `+0x98` as a DRAM strap register at boot. Either the flash block is elsewhere or the strap field is a different offset. Logic-analyser the SPI pins while the stock loader reads JEDEC ID, then move `SPI_CTRL_BASE` in `drivers/hal_flash.c`. |
| Flash MMAP window | `0xAFC00000` | unverified | Probe with the loader: `dump AFC00000 16` over serial. If it echoes `NCRC`, this is right. |
| Demodulator | `0xB8003000` | unverified | I²C-scan the tuner's bus; the demod answers on one of `0x0C..0x60`. Scope the 22 kHz pin while `tuner_set_tone22k()` toggles. |
| Demux | `0xB8004000` | unverified | Feed a known TS and check `demux_packets_seen()` increments. |
| A/V decoder | `0xB8006000` | unverified | Watch `AVDEC_STATUS` bit 0 (vsync) after a successful lock. |
| C3503 GMA layer 0 | registers `0xB8006300/0xB8006304`; 0x28-byte head in DMA RAM | **AliSimulator C3503 model verified; physical silicon unverified** | `hal_osd.c` builds the C3503 GMA head and points it at the 720x576 ARGB1555 buffer (`0x01C00000` DMA). The packed dump boots with strict CRC and AliSimulator captures the custom MENU as nonblack GMA output. Confirm register/head layout and pixel format against the exact board SDK or a known-good receiver before hardware use. |
| OSD framebuffer | `0xA1C00000` uncached alias; DMA phys `0x01C00000` | **AliSimulator C3503 model verified; physical silicon unverified** | `osd_init()` checks the link/uncached aliases; it does not prove the physical display engine fetches this address. Never infer receiver compatibility from emulator capture. |
| Front-panel LED (CH455) | mailbox `0xB8070004` `(cmd<<8)\|data` | **spec MMIO unverified on silicon**; CH455 wire protocol verified vs WCH CH455DS1 v1C | CH455 is a 2-wire SCL/SDA 4-digit common-cathode LED/key-scan chip, **not** a video encoder and **not** memory-mapped. How the SoC bridges `0xB8070004` to SCL/SDA is UNKNOWN — needs measurement on silicon (logic analyser on front-panel SCL/SDA while writing `"bOOt"`). Fallback: `-DCH455_TRANSPORT_GPIO=1` bit-bangs open-drain SCL/SDA. Digit order (`CH455_LEFTMOST_DIG=3` vs `0`) is board wiring. |
| IR receiver FIFO | M6303 at `0xB8018100`; byte count `+0x01`, run-length FIFO `+0x08`, interrupt status `+0x07` | AliSimulator C3503 model and custom firmware key script verified | `driver_ir.c` decodes the run-length stream as NEC; MENU, UP, DOWN, OK and EXIT were consumed in the simulator. Exact physical receiver behavior still needs evidence tied to the particular hardware image and board. |
| IR NEC GPIO fallback | `0xB802E004` bit 7 | unverified | Enable with `-DIR_DEFAULT_BACKEND=2` (`BOTH`) if the MMIO block is absent. Run `ir_learn(1)` and press every key: all non-spec scancodes in `k_unverified_map` are starting hypotheses until captured. |
| GPIO groups | 8 pins per byte | unverified for this die | SDK describes 5 groups / 159 ports on a different member of the family. |

## 3. Partition map — two maps, deliberately not merged

The specification (implemented here, and what `tools/pack_fw.py` enforces):

```
0x000000  bootloader    128 KiB   never written by this firmware or its tools
0x020000  maincode      3.5 MiB
0x3A0000  logo           128 KiB
0x3C0000  defaultdb      128 KiB
0x3E0000  userdb A        64 KiB
0x3F0000  userdb B        64 KiB
```

The dump that was actually measured:

```
0x000000  bootloader   (ends 0x1FE00)
0x01FE00  HDCPKey
0x021000  commondata   2.87 MiB
0x2E0000  defaultdb
0x30FF80  SysData
0x320000  DefTurnRoundKey
0x32FF80  TurnRoundKey
0x34FF80  userdb        (record magic 0x12345678, stride 0xD00)
```

They are not the same layout. The checked-in `dump202611220912.abs` makes the
conflict concrete: it is an ALi NCRC chunked image with `blcommondata` at
`0x020000`, `commondata` at `0x021000`, and the vendor `maincode` chunk header at
`0x022000`. This tree's `pack_fw.py` instead writes a **flat** payload starting
at `0x020000`. Therefore `make flash --base dump202611220912.abs` would overwrite
vendor chunk metadata/data even though it preserves bytes below `0x020000`.
`pack_fw.py` now detects a root NCRC chain and refuses that operation.

**Do not write any image to a real unit until the image container, chunk offsets,
partition map, bootloader expectations, and recovery path are reconciled for
that exact unit.** The packer's 128 KiB bootloader-preservation check alone does
not establish compatibility with this dump. Its flat 4 MiB output without a
base has an erased bootloader and is only for a verified serial-loader workflow;
it is not a vendor `.abs` image.

## 4. Bench checklist, in order

Do these in sequence. Each step assumes the previous one passed.

1. **Power + console.** Connect the UART, 115200 8E1 (not 8N1 — the ALi loader
   uses even parity). Expected first line:
   `=== ALi M3510C DVB-S2 receiver, firmware 1.0.0 (...) ===`
2. **Chip identity.** `[soc] chip id 0x.... rev ..` must be a plausible value,
   not `0x0000` or `0xFFFF`. Record it — it decides which SDK headers apply.
3. **Flash.** `[flash] JEDEC 0x........` and `[flash] host RAM backend` only on a
   PC. On the box, a JEDEC read failure means the controller mapping is wrong
   (§2), and `flash_selftest()` staying quiet means the MMAP window is wrong.
4. **Database.** `[db] ... 3 sats, 0 tps, 0 channels` on a factory unit. Save
   once, power-cycle, and confirm the sequence number advanced and the bank
   alternated (A→B→A).
5. **Display.** `[init] display ok` and a banner on the TV. If the banner is
   missing but the console is alive, the framebuffer address is wrong: the line
   `[osd] framebuffer at 0x........, expected 0x81C00000` tells you what the
   linker actually produced.
6. **Tuner.** Manual scan of a known transponder. `[scan] 3727 MHz: locked`
   means demod + LNB control work; `no lock` means §2 rows 3.
7. **Remote.** Verify MENU (`0x09`), UP (`0x40`), DOWN (`0x19`), OK (`0x44`) and
   EXIT (`0x45`) first — every menu screen is operable with those five keys alone.
   Then `ir_learn(1)` and capture POWER, digits, volume, CH±, colours; replace
   `k_unverified_map` in `drivers/driver_ir.c` with measured values.
8. **Scan.** Blind scan sweeps each satellite's LO bands (C: IF 950..2150 below
   `lo_low_mhz`; Ku: 950..2150 above `lo_low_mhz` / `lo_high_mhz` with 22 kHz
   auto tone), H then V, stepping `2/5 * SR` clamped to 4..20 MHz (11 MHz at
   27.5 Msym/s). Verify lock on a known active transponder first via TP List →
   Edit Transponder → Save & Test Lock.
9. **USB.** Export the database, edit it on a PC, import it back. A corrupted
   file must be rejected, not half-applied.
10. **Network.** Not expected to work yet (§7).

## 5. Recovery

The box is unbrickable as long as the bootloader survives — which is why this
firmware refuses to write anywhere below `0x020000`.

Serial loader: 115200 8E1, `d` for the prompt, then `dump`, `transfer`, `burn`,
`reboot`. The loader jumps to `0xBFC00000` on reset, which is the boot ROM's
alias — no image can take that away.

If the bootloader *is* gone, you need a programmer clip on the SPI NOR. Keep a
full-chip read of a working unit before you start.

## 6. What is actually tested here

`make test` runs ten host suites against the real code:

| Suite | What it proves |
|---|---|
| `db` | magic/CRC rejection, A/B failover, both banks corrupt → factory, channel navigation, stable sort |
| `demux` | PSI reassembly across packet boundaries, MPEG-2 CRC rejection, continuity-counter gaps |
| `ir` | spec keymap (`09/40/19/44/45`), MMIO FIFO pop/release & repeat gating, NEC decode with jitter, complement-check rejection, CH455/IR MMIO non-aliasing |
| `si` | PAT→PMT→SDT with CA descriptor, DVB text, EIT short events, MJD→date including the 2000-02-29 leap day, repeated sections not duplicating events |
| `int64` | `__udivdi3`/`__divdi3`/shifts/compares against native 64-bit arithmetic |
| `libc` | `snprintf` flags/width/negative padding, CRC32 variants |
| `usb` | backup file CRC, corruption detection, import, OTA header validation, oversize refusal, bootloader untouched |
| `sat2ip` | SSDP answer with the correct LOCATION, DESCRIBE/SETUP/PLAY/TEARDOWN, RTP header and sequence |
| `osd` | ARGB1555 packing, edge/negative clipping, glyph fallback, 95-printable-ASCII keyboard coverage, No-Program/dialog bounds, CH455 segment masks, diff-write suppression, `0xB8070004` mailbox words |
| `menu` | Stage 2/3/4 transitions & LED text, depth-8 stack with parent cursor restore, edit commit vs EXIT revert, PIN reject/accept with 5 keys only, default-NO factory reset, unterminated 24-byte name sort, overlay expiry |

Writing the `si` suite paid for itself immediately: it caught a real decoder bug —
EIT `running_status` is bits 7:5 of the event's flags byte, and the first version
shifted the whole byte instead, so no event was ever marked as on-air.

What that does **not** prove: any register write. Those are hypotheses until §4.

## 7. Not in this tree

* **lwIP.** `net/net_lwip_glue.h` fixes the contract and ships a mock; the stack
  itself is a separate porting job.
* **RT5370 USB Wi-Fi driver.** The adapter is documented for this receiver, but a
  USB host stack + that driver is a project of its own. Until it exists,
  `net_init()` fails cleanly and the Wi-Fi screens report "no adapter".
* **CH455 SoC bridge & panel wiring.** The CH455 chip protocol itself is now
  implemented from WCH CH455DS1 v1C (sys `0x48`, DIG0..3 `0x68/6A/6C/6E`, key
  read `0x4F` §6.3). What is still unknown on silicon is how `0xB8070004` reaches
  its 2-wire bus (or which GPIOs carry SCL/SDA), and which DIG pin is leftmost.
* **Wi-Fi hardware.** See above: the RT5370 driver is not in the tree.
* **Executed code.** The image builds, is verified statically (`docs/BUILD.md`) and
  now *executes* — in `sim/`, a MIPS32 interpreter plus a model of the registers
  this firmware touches (`docs/SIMULATOR.md`). It boots, draws its menu, answers
  the remote and round-trips its database through an emulated SPI NOR. It has
  still never run on a receiver, and the simulator encodes the same assumptions
  the firmware does — a wrong base address is wrong in both places and looks fine
  in both. So §2 stands unchanged: the register maps remain hypotheses until §4
  is walked.
* **A full-chip image.** `make flash` needs a 4 MiB base, but an own-unit dump is
  not automatically compatible. The packer refuses the supplied NCRC dump; the
  matching flat layout and a safe loader/recovery path are still unverified.

## 8. Reading the boot log

```
[init] display ok          optional blocks print FAILED (continuing) — the box still boots
[db] bank A seq 2: ...     which bank won and why
[scan] 3727 MHz: locked    per-transponder progress, one line each
[key] scancode 0x09 -> MENU   every remote scancode and mapped key, for building the key map
```

A `PANIC:` line means an assertion in `OSAL_ASSERT` fired; the message names the
condition. Nothing in this tree panics on a hardware failure — only on a
programming error, which is the point.
