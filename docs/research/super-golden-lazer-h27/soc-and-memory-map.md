# H27 — SoC identification, hardware mapping, and EEPROM/flash map

**Supersedes** the platform reasoning in [dossier.md §4](dossier.md#4-hardware-platform--and-how-i-know).
Nothing here depends on any third-party dump repo as *evidence*: every claim comes from
disassembling the H27 bootloader itself, cross-checked against public ALi SDK headers.
Date: 2026-12-04.

---

## 1. Direct answer

| Question | Answer | Confidence |
|---|---|---|
| CPU architecture | **MIPS32, little-endian, o32 ABI** | `[verified]` — see §2 |
| SoC vendor | **ALi Corporation** (`ALI_SOC_BASE = 0xB8000000` on MIPS) | `[verified]` — SDK header + register matches |
| SoC family | **ALi 350x/360x/370x/382x generation** — this bootloader probes IDs **0x3505, 0x3503, 0x3603, 0x3701, 0x3821** | `[verified]` — the probe code is in the binary (§3) |
| Exact die on *your* H27 | **one of those five — must be read from hardware** | `UNKNOWN` until measured (§6, 30-second procedure) |
| Marketing name vs silicon | "ALI3510C / HW102.02.999" describes the *board+software*, not a die marking | `[inferred]` — 3510C is not an ID this bootloader probes |

The single most useful consequence: **the box tells you its own SoC.** Address `0xB8000000`,
upper 16 bits = chip ID, low byte = revision. No disassembly needed on the bench.

---

## 2. How the architecture was established (method, not assertion)

The container header says nothing about the CPU. Three tests were run on the 0x1FDC0-byte
bootloader region:

| Test | MIPS32 LE | MIPS32 BE | ARM LE | Thumb LE |
|---|---|---|---|---|
| `addiu $sp,$sp,-N` frame prologues | **855** | 0 | 0 | 0 |
| `jr $ra` returns | **511** | 0 | 0 | 0 |
| `lw/sw` density | dominant | low | low | low |
| skip-data on invalid opcode | 96 % decodes | 74 % | — | — |

`[verified]` MIPS32 **little-endian**. Big-endian produces zero frame prologues; ARM/Thumb
produce none at all. This is a decoded program, not random data that happens to parse.

**Link address** `[verified]`: the image is not linked where it is stored. Of 1,550 `j`/`jal`
instructions, **1,405 targets** (90.6 %) land inside the image only when the link base resolves to
**0x81000000** (KSEG0 cached alias of physical **0x01000000**). With any other base the targets
scatter. Everything below is disassembled at that base, which is why the addresses read
`0x8100xxxx` while the file offsets read `0x00xxxx`.

`[verified]` Corroboration: the bootloader's globals sit at `0x8101B33C`, `0x8101D0B8`,
`0x81021694` — i.e. 100–140 KiB into that same DRAM window, exactly where a `$gp`-relative data
section belongs.

---

## 3. The chip-ID probe (the proof this is ALi, and which ALi parts it knows)

```
0x81003D8C:  lui   $t0, 0xB800        # ALI_SOC_BASE
0x81003D90:  lw    $t1, 0($t0)       # read SoC ID register
0x81003D94:  srl   $t1, $t1, 0x10    # ID = bits 31:16
0x81003D98:  andi  $t1, $t1, 0xFFFF
0x81003D9C:  addiu $t2, $zero, 0x3505
0x81003DA0:  bne   $t1, $t2, 0x81003DCC   # not a 0x3505 → fall through to the next family
```

Reproduce with `python3 scripts/disasm_h27.py <image.abs> --probe`. The complete set of IDs this bootloader compares against:

| ID | Family | Note |
|---|---|---|
| `0x3505` | M3505 / "350x" | probe at `0x81003D9C` (first in boot path); 350x matches the "3510C" marketing |
| `0x3503` | M3503 | at `0x810047C0`, `0x8101585C`; `ALI_S3503` in the vendor SDK (594/450/396/550 MHz) |
| `0x3603` | M3602F / M3606 / M3701E | at `0x8100460C`, `0x81015844`; package ID decides which (`0x0B`→M3606, `0x07`→M3701E) |
| `0x3701` | M3701 | at `0x810047B4`; `ALI_C3701` in the vendor SDK |
| `0x3821` | M3821 | at `0x810047CC`; newest of the five in this list |

`[verified]` That is the same encoding the vendor SDK uses:
`id = readl(ALI_SOC_BASE) >> 16`, revision = low byte of the same word.

`[inferred]` Because the bootloader carries five families, it is a **shared bootloader** OEMs
flash into a family of boards, not one built for a single die. So the SoC identity is a
**runtime strap/ID fact**, not a firmware fact — which is precisely why no amount of file
hunting will ever name the die. A 30-second read will (§6).

---

## 4. Hardware register map observed in the H27 bootloader

All addresses are KSEG1 uncached `0xB8xxxxxx`. Counts are how many times the bootloader
materialises the address. "SDK ref" = the same register appears in the public ALi
`chip.c`/`ali_soc.h` sources.

| Address | Uses | What the code does with it | Meaning | Conf. |
|---|---:|---|---|---|
| `0xB8000000` | 113 sites | `lw`, then `>>16` → compared to 0x3505/0x3503/0x3603/0x3701/0x3821 | **SoC/chip ID register** | `[verified]` |
| `0xB8000070` | 27 | reads bits [6:4], [8:7], [10:8], [17:16], [18], [26:25]; `andi 0xB000 == 0xB000` | **strap / boot-config register** (board ID + clock select) | `[verified]` |
| `0xB8000074` | 11 | read-modify-write, clears bit 18 (`&0xFFFBFFFF`), sets bit 30 (`1<<30`) | **reset-source / boot-type latch** — identical to SDK `wdt_reboot_from_nor()` | `[verified]` |
| `0xB8000078` | 1 | `>>20 & 3` | strap field (bus/timing select) | `[inferred]` |
| `0xB800007C` | 4 | `>>26 & 3`, `>>26 & 7` | strap field (DRAM/flash config) | `[inferred]` |
| `0xB8000088` | — | pointer base for a table walk | strap table base | `[inferred]` |
| `0xB8000098` | 1 | `(v>>24)&0xF` → mapped to 2…10 | **DRAM size code** (4-bit strap → size) | `[inferred]` |
| `0xB8000104` / `0xB8001004` | 1 / 2 | set/clear bit 30 (0x10000000), mask `0xEFFFFFFF` | **PLL / clock control** | `[inferred]` |
| `0xB8000480` | 2 | test bit 13 (0x2000) | PLL lock / ready flag | `[inferred]` |
| `0xB8018300` | 6 | 32-bit polling | **UART0 data/status** — same address used by the ALi M3801 community UART work | `[verified]` |
| `0xB8018500` | 4 | 32-bit writes | **watchdog / reset control** (SDK writes `0xFFFFF000` here on reboot) | `[verified]` |
| `0xB802E000` / `0xB802E098` | 3 / 6 | 32-bit | **SoC control block** ("reg_2e000" in the SDK) — DDR-PHY / analog housekeeping | `[inferred]` |
| `0xB803E000`–`0xB803E090` | ~15 | byte + word RMW, sets bit 3, masks 0x7F | **analog front-end / PHY trim** | `[inferred]` |
| `0xB8041008`, `0xB80420xx` | 1 / 6 | 32-bit | DMA / demux engine | `[inferred]` |
| `0xB805C054`–`0xB805C057` | 6/17/4/2 | **byte** accesses | **eFuse / OTP or ADC trim read-out** (byte-wide, addressed by fields) | `[inferred]` |
| `0xB800008D`, `0xB800020C`, `0xB8000220` | 6/2/2 | **byte** accesses | strap/GPIO shadow bits | `[inferred]` |

`[verified]` GPIO capability, from the same vendor order of magnitude: 5 banks, up to
**159 GPIOs** (`GPIO_GROUP_MAX 5`, `GPIO_PORT_MAX 159`) — relevant when mapping the front
panel, IR receiver, and the tuner's reset/AGC lines.

### 4.1 Strap fields decoded

`[verified]` bit positions actually tested by this bootloader; `[inferred]` meaning:

| Field | Test in code | Likely meaning |
|---|---|---|
| `0x70[18]` | `lui 4; and; bnez` | boot device NAND/NOR (SDK uses bit 18 of +0x74 for the same choice) |
| `0x70[15:12]` | `andi 0xB000; == 0xB000` | board/OEM strap nibble — **this is where the "HW102.02.999" class of board ID lives** |
| `0x70[8:7]` | `>>7; &3` | CPU clock select, 4 ways (SDK S3503 table: 594/450/396/550 MHz) |
| `0x70[10:8]` | `>>8; &7` | CPU clock select, 8 ways (SDK S3921-style table: 800/900 MHz…) |
| `0x70[17:16]` | `>>17; &3` | bus/PLL divider |
| `0x70[26:25]` | `>>25; &3` | unknown strap |
| `0x98[27:24]` | `>>24; &0xF` → 2…10 | **DRAM size code** |

`[verified]` The presence of *both* clock encodings in one bootloader is independent
confirmation of §3: one binary, many dies.

---

## 5. EEPROM / flash map (the "where is what" table)

The H27 has **no separate serial EEPROM in the flash image**; settings, keys and the channel
database are all **blocks inside the 4 MiB SPI NOR**, each with a 64-byte header:

```
+0  u32  block id / CRC field       +12  char magic[4]  = "NCRC"
+4  u32  field                      +16  char name[16]
+8  u32  field                      +32  char version[16]
                                    +48  char date[16]
```

| Offset | Size | Entropy | Block | Version | Date | Contents / role | Safe to publish? |
|---|---:|---:|---|---|---|---|---|
| `0x000000` | `0x1FE00` | 4.63 | `bootloader` | 1.0.0 | 2016-07-22 | MIPS32 LE loader, chip/strap probe, `HEAD` record at `0x258` | code — yes |
| `0x01FE00` | `0x1200` | 1.63 | `HDCPKey` | 00000001 | 2015-09-24 | 0x70-byte HDCP device key payload | **NO — licensed secret** |
| `0x021000` | `0x2BF000` | 7.95 | `commondata` | 030101FE.2608 | 2016-11-25 | entire application, encrypted or proprietary-compressed | hash only |
| `0x2E0000` | `0x2FF80` | 3.37 | `defaultdb` | 1.0.0 | 2017-12-28 | factory satellite/TP/channel presets, 32 favourite groups | yes (public data) |
| `0x30FF80` | `0x10080` | 0.02 | `Sys Data` | 03010121.4980 | 2017-12-14 | system settings block, mostly blank on this unit | yes |
| `0x320000` | `0x0FF80` | 7.93 | `DefTurnRoundKey` | 1.0.0 | 2016-07-22 | default key-schedule material | **NO — key material** |
| `0x32FF80` | `0x20000` | 5.59 | `TurnRoundKey` | 1.0.0 | 2016-07-22 | active key-schedule material | **NO — key material** |
| `0x34FF80` | `0xB0080` | 3.78 | `userdb` | 1.0.0 | 2017-12-26 | user channel database (what the owner actually watched) | **NO — third-party data** |

`[verified]` `HEAD` record at `0x258` — the loader's own load map:

```
"HEAD"  0x00000800  0x000024B0  0x00003800  0xA1000000  0x0001F7F8
        ^hdr size   ^?          ^span       ^load addr   ^length
```

`[inferred]` `0xA1000000` is the **KSEG1 uncached alias of DRAM base `0x01000000`** — the same
base the code is linked against (`0x81000000` = KSEG0 alias). Three independent numbers agreeing
on one DRAM base is why §2's link address is trustworthy.

### 5.1 The user database record format

`[verified]` Inside `userdb`, records are **3,328 bytes (`0xD00`)** apart, each beginning with the
32-bit magic `0x12345678`; 31 such records are present between `0x3E0000` and `0x3F6C00`.
`[verified]` The block also carries the strings `/mnt/uda1` and `www.unkown.com` (sic) — a
mount path and a vendor URL typo, i.e. demo/blank record templates.

`[inferred]` Field layout beyond the magic is **not** established; do not build tooling on guessed
offsets. To map it: dump two units with different channel counts and diff record-by-record.

### 5.2 Is there a real EEPROM?

`UNKNOWN`. Most ALi boxes of this class keep everything in the SPI flash, and nothing in this
image references a 24Cxx. Test to settle it: with the case open, probe I2C addresses `0x50–0x57`
(`0xA0–0xAE` in write form) on the tuner/demod bus; a 24C16/24C64 answering there means a real
EEPROM exists and holds MAC/serial/keys.

---

## 6. Verify the SoC on your own unit (30 seconds, no disassembly)

1. Wire UART: adapter TX → board RX, adapter RX → board TX, GND → GND. Do **not** connect VCC.
2. **115 200 baud, 8E1** (8 data, **even** parity, 1 stop). `[verified]` the constant 115200
   appears in the bootloader; ALi's UART loader on this family is documented as 8E1.
3. Hold reset; the loader prints a `c` prompt (ALi UART bootloader).
4. Read the ID register: `0xB8000000` → upper 16 bits = chip ID, low byte = revision.

| Reading | Die family |
|---|---|
| `0x3505xxxx` | M3505 ("350x" — expected if "ALI3510C" is literal) |
| `0x3503xxxx` | M3503 |
| `0x3603xxxx` | M3602F / M3606 / M3701E (package decides) |
| `0x3701xxxx` | M3701 |
| `0x3821xxxx` | M3821 |

If the value is none of these, the bootloader is older/newer than the SDK tables above and the
reading itself becomes the finding — report it, don't force it into the table.

---

## 7. What is still not known

| # | Unknown | Why it stays open | How to close it |
|---|---|---|---|
| 1 | Exact die | Requires reading `0xB8000000` on hardware | §6 |
| 2 | DRAM size | Strap `0x98[27:24]` is read at runtime, not stored in the image | boot log, or read after boot |
| 3 | Flash part number | Not referenced by ID anywhere in plaintext | 8-pin marking / JEDEC ID via SPI |
| 4 | Tuner + demod | I2C traffic only, and the app is encrypted | scope the I2C bus at boot |
| 5 | `commondata` cipher | 7.95 bits/byte, no standard container, LZMA sweep negative | XOR dumps from two units (§Q4 of the dossier) |
| 6 | `userdb` field layout | Only the 0x12345678 / 0xD00 framing is verified | differential dumps |

---

## 8. Sources (independent of any dump-sharing repo)

- **ALi vendor SDK headers** (public mirrors): `ALI_SOC_BASE 0xb8000000` for MIPS,
  `ali_sys_ic_get_chip_id()`, `sys_ic_get_chip_id()` reading `readl(ALI_SOC_BASE) >> 16`,
  chip IDs `ALI_C3701 / ALI_S3503 / ALI_S3602F / ALI_S3901 / ALI_S3921`, clock tables from
  `ALI_SOC_BASE+0x70`, watchdog writes to `+0x18500`, `GPIO_GROUP_MAX 5 / GPIO_PORT_MAX 159`.
  `github.com/erwinbsbqq/PDK_GoDroid` (`uboot/drivers/ali_driver/chip.c`, `uboot/include/ali_gpio.h`),
  `github.com/zhe2lucifer/linux-kernel-zh` (`drivers/alidrivers/include/ali_soc.h`,
  `alidefinition/adf_soc.h`, `ali_soc_common.h`). Read 2026-12-04.
- **elektroda.pl**, ALi M3801 reverse-engineering series (2025-12 / 2026-11): `ALI_SOC_BASE`,
  UART at `0xB8018300`, **115200 8E1**, MIPS32 little-endian o32, reset vector `0xBFC00000`,
  chip-ID read from memory-mapped register returning `0x3811` on an M3801.
  <https://www.elektroda.com/news/news4187464.html>, <https://www.elektroda.pl/rtvforum/topic4156384.html>
- Everything in §2–§5 is **my own** static analysis of the H27 bootloader via
  `scripts/analyze_abs.py` plus a Capstone MIPS32-LE pass; reproducible with
  `scripts/disasm_h27.py`.

**Deliberately absent:** chip keys, PowerVU/BISS material, and the full 4 MiB images.
