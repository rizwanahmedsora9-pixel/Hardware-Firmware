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
| Applications link at `0x81000000` | 1405 of 1550 jump targets land in-image at that base; `HEAD` block load address `0xA1000000` = KSEG1 alias of DRAM `0x01000000` |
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
| OSD | `0xB8005000` | unverified | The framebuffer address (`0x81C00000`) is what matters most; check it with `osd_init()`'s report. |
| Video encoder | CH455 via `+0x2E098` | unverified | The part is from the specification; no datasheet was available here. Capture a working board's I²C traffic and fix `k_init_pal` / `k_init_ntsc` — they are written as a table for exactly this reason. |
| IR GPIO | `+0x2E000` bit 7 | unverified | `ir_learn(1)` then press keys: the real NEC codes print on the console. Replace the starting map in `drivers/driver_ir.c`. |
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

They are not the same layout. **Do not write a flashed image over a real unit
until you have reconciled them.** The safest path is `make flash` with
`--base original_dump.bin`: the tool then only replaces the maincode window and
leaves everything else byte-identical. `pack_fw.py` refuses to run without
`--base` unless you are writing a whole-chip image through the serial loader
anyway, and it always refuses to touch `0x0..0x1FFFF`.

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
7. **Remote.** `ir_learn(1)`, press POWER. If the printed code differs from the
   table, fix the table — the decoder itself is already tested (see §6).
8. **Scan.** Blind scan from 3400 to 4200 MHz. Expect roughly 100 transponders
   per satellite in ~4 minutes at 2 MHz steps.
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

`make test` runs five host suites against the real code:

| Suite | What it proves |
|---|---|
| `db` | magic/CRC rejection, A/B failover, both banks corrupt → factory, channel navigation, stable sort |
| `demux` | PSI reassembly across packet boundaries, MPEG-2 CRC rejection, continuity-counter gaps |
| `ir` | NEC decode with 10 % timing jitter, complement-check rejection, repeat frames, noise immunity |
| `si` | PAT→PMT→SDT with CA descriptor, DVB text, EIT short events, MJD→date including the 2000-02-29 leap day, repeated sections not duplicating events |
| `usb` | backup file CRC, corruption detection, import, OTA header validation, oversize refusal, bootloader untouched |
| `sat2ip` | SSDP answer with the correct LOCATION, DESCRIBE/SETUP/PLAY/TEARDOWN, RTP header and sequence |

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
* **CH455 datasheet.** Init sequences are a table to be corrected, not a reference.
* **Wi-Fi hardware.** See above: the RT5370 driver is not in the tree.
* **Executed code.** The image builds, is verified statically (`docs/BUILD.md`) and
  now *executes* — in `sim/`, a MIPS32 interpreter plus a model of the registers
  this firmware touches (`docs/SIMULATOR.md`). It boots, draws its menu, answers
  the remote and round-trips its database through an emulated SPI NOR. It has
  still never run on a receiver, and the simulator encodes the same assumptions
  the firmware does — a wrong base address is wrong in both places and looks fine
  in both. So §2 stands unchanged: the register maps remain hypotheses until §4
  is walked.
* **A full-chip image.** `make flash` needs `original_dump.bin` from your own unit,
  and it will tell you so.

## 8. Reading the boot log

```
[init] display ok          optional blocks print FAILED (continuing) — the box still boots
[db] bank A seq 2: ...     which bank won and why
[scan] 3727 MHz: locked    per-transponder progress, one line each
[key] POWER (addr 00 cmd 45)   every remote code, for building the key map
```

A `PANIC:` line means an assertion in `OSAL_ASSERT` fired; the message names the
condition. Nothing in this tree panics on a hardware failure — only on a
programming error, which is the point.
