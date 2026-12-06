# Complete Hardware, Firmware, File Behavior & AliSimulator Reference (Android Simulator Blueprint)

**Generated:** 2026-12-06 · **Branch:** `arena/7dd0280c-hardware-firmware` (base `3bfa8a729fce1114bade5699007c4070ca949f6d`)  
**Repository:** `rizwanahmedsora9-pixel/Hardware-Firmware`

> **Epistemic labels (`AGENTS.md` Rule 5):**
> - `[verified]` — directly read from repository source files, binary inspection, or recorded test runs here.
> - `[inferred]` — derived logically from verified evidence (reasoning stated).
> - `[speculative]` — hypothesis needing hardware measurement.
> - `UNKNOWN` — not established on physical silicon.
>
> **Hardware safety notice:** `[verified]` No binary in this repository has been flashed or tested on physical hardware by repository tools or CI. Peripheral register maps outside the verified SoC ID / UART / watchdog / reset latch remain **model-verified only** or **unverified on silicon**. Do not treat emulator execution as proof of physical receiver safety.

---

## 1. Repository & Artifact Inventory (Exact Sizes & Hashes)

`[verified]` Computed directly via Python `hashlib` against workspace files on 2026-12-06.

### 1.1 Binary Artifacts

| Path | Role | Size (bytes) | SHA-256 | SHA-1 |
|---|---|---:|---|---|
| `vendor/dump202611220912.abs` | Reference 4 MiB ALi C3503C vendor dump (`HW102.02.999`, build 5079, 13 linked chunks) | `4,194,304` | `469a1f0be5600b3bd69962105c54774256607d3cd6268993ccbb1812e39b00f6` | `abca1371e892857ccb5dfca478a464a37dc1c9d1` |
| `vendor/AliSimulator_Repacked_Remote_App_Source.zip` | Read-only upstream AliSimulator source archive (1,878 ZIP entries) | `5,869,562` | `ba388543921c849a133d15bc42f766eb26ec0bb7ac3654fe22687299fad02f21` | `10a777d6952172db079dc34b6c8ca570da9aef54` |
| `ali_m3510c_fw/dist/ali_m3510c_fw.bin` | Custom raw flat maincode payload (no header, load at `0x80000200`) | `154,446` | `08bed6314909e86f5219fb3d0f1f9a3cdfc3afad40747bb6813cccfea0ec5b5c` | `9be0b0d73b2c3da2afcd8f60a404b2db8f3bd820` |
| `ali_m3510c_fw/dist/FIRMWARE.BIN` | Custom payload wrapped in 36-byte `ALIFW01` OTA header | `154,482` | `6df508f224fe7a7dcd35f4709d80f020aad6ada973b9edcfcad32875fe717498` | `5e74af4dcbfdf82525286a275e33fc1dcbf3122b` |
| `ali_m3510c_fw/downloads/firmware.abs` | Prebuilt 4 MiB repacked NCRC image (2026-12-05) | `4,194,304` | `d49a0ee929c7ce2c04f81fbfd5fb91625b85cba2cc07c85a10e689547efc8514` | `7d1888930f3ac91b6a0fb2f89cdc6f11a87b75b2` |
| `ali_m3510c_fw/builds/0001/firmware_0001.abs` | Archived build #0001 (`baseline`, 2026-12-06 06:52 UTC, payload 154,862 B) | `4,194,304` | `683a17b750450554b05e544fb6d0450cf6d79ea376e72e8de7730861dfec0c82` | `9af24bdb5f3cbbcbac3777ab969cea94ac11bfcb` |
| `ali_m3510c_fw/builds/0002/firmware_0002.abs` | Archived build #0002 (`TV preview fit and wider menu`, 2026-12-06 08:33 UTC, payload 154,862 B) | `4,194,304` | `8fc1aaea951ed767ac430c701f1668c15a370e48b54e7d7db903a4852436da40` | `736c800563fd8664a4f1d0bdfcdb817640f3aac0` |
| `alisimulator/dumps/firmware_0002.abs` | Auto-loaded copy in standalone AliSimulator (byte-identical to build #0002) | `4,194,304` | `8fc1aaea951ed767ac430c701f1668c15a370e48b54e7d7db903a4852436da40` | `736c800563fd8664a4f1d0bdfcdb817640f3aac0` |

### 1.2 Other Circulated H27 Hashes (Documented, Not Vendored in Git)

`[verified — docs/research/super-golden-lazer-h27/dossier.md §5.3 & hw102_workaround.py]`

| Identifier | Size (B) | Hash | Notes |
|---|---:|---|---|
| `dump202611220641.abs` | `4,194,304` | SHA-256 `fea5556ed0c181418485a5d8d06fbe7b55522027df74a630530941cb931425d5` | Working unit dump, bootloader `1.0.0` (differs from `0912.abs` only in `0x3E0000..0x3F78C0`) |
| `d.abs` | `4,194,304` | SHA-256 `786aa2b7c48ed51e237dad805317bdbce375ca9114336dfe7950927e6bf50087` | Same product line, bootloader `2.0.0`, 65.2% sector diff |
| `patched.bin` | `4,194,304` | SHA-256 `f495d1a777b781b1450ae5a782d527081e387e224d945d88c0183f972081c5a4` | 18.7% diff (`0x1F0000..0x2BFFFF`) |
| `HW102.02.999-V-5079-By-www.receiveroption.com.abs` | `4,194,304` | SHA-1 `b1572174fac6da422591b6e9049a9696049af0cd` | Recognized by `hw102_workaround.py` |
| Vendor decompressed `maincode` (build 5079) | `9,773,336` | SHA-256 `76f025bddfdaace40eb42f4706e49c9f585c13557dd166d37c72bb313db4bb2b` | From `[0x22080, 0x2BC381)` |
| Vendor `dump_P1.abs` decompressed `maincode` | `9,773,336` | SHA-256 `f9ae888fe2050e0e636f085babb04e657dbb309f37b3c4907b877071df672e39` | Identical to build 5079 except 1 MIPS `BNE` at `0x2426F8` patched to `NOP` |

### 1.3 Top-Level Source Size

`[verified — wc -l]`
- `alisimulator/cpp/emulator/`: **9,784 lines** (6 files, pure C++17, zero external libs)
- `alisimulator/src/` + `chips/` + `run_tv.py`: **28,615 lines** (49 Python files)
- `ali_m3510c_fw/` (`boot/`, `linker.ld`, `main.c`, `os/`, `drivers/`, `app/`, `net/`, `tools/`): **15,563 lines**

---

## 2. Target Hardware Platform (`Super Golden Lazer H27` / `ALi M3510C` / `C3503C`)

| Property | Value | Status & Provenance |
|---|---|---|
| Marketing name | Super Golden Lazer H27 (also spelled Lazer/Laser/Lazier/Laiser) | `[verified]` `dossier.md §1–2` (sticker brand, no vendor datasheet) |
| Device class | DVB-S / DVB-S2 HD FTA satellite set-top box | `[verified]` `dossier.md §1` |
| Hardware version string | `HW102.02.999` (`V-5079` = `osd_string` resource counter `03010121.5079`) | `[verified]` `dossier.md §5.2` |
| CPU ISA & ABI | MIPS32r2 + MIPS16e, **little-endian**, o32 ABI (`24KEc` / `24Kf`, custom FW soft-float) | `[verified]` `soc-and-memory-map.md §2` (855 stack prologues, 511 `jr $ra`, 0 BE/ARM) |
| SoC base MMIO | `ALI_SOC_BASE = 0xB8000000` (physical `0x18000000`, 16 MiB window) | `[verified]` `soc-and-memory-map.md §3–4` |
| Chip ID register | `REG32(0xB8000000)`: bits `[31:16]` = chip ID, `[15:12]` = product variant (`0xC` = C3503C, `0xD` = C3503D), `[7:0]` = revision | `[verified]` `soc-and-memory-map.md §3`, `chips/c3503.py:9-15` |
| Bootloader probed IDs | `0x3505`, `0x3503`, `0x3603`, `0x3701`, `0x3821` (**`0x3510` is NOT probed**) | `[verified]` `soc-and-memory-map.md §3` (113 reads of `0xB8000000`) |
| Simulator-selected profile | Family `C3503`, chip ID `0x3503`, variant `0xC000` → word `0x3503C000` (chip code `0x10050`; C3503D is `0x3503D000` / `0x10051`) | `[verified]` `chips/c3503.py:9-17`, `FINAL_REPORT.md §6` |
| CPU clock / CP0 Count | SDK S3503 table: `594 / 450 / 396 / 550 MHz` from `0xB8000070[8:7]`. Custom FW assumes `BOARD_CPU_MHZ = 594` (CP0 Count = `297 MHz`, `297,000 ticks/ms`). Simulator defaults `count_hz = 100 MHz` (C++ core ratio `count_hz / cpp_ips = 100e6 / 50e6 = 2` ticks/insn). | `[verified]` `hal_ali3510c.c:34`, `chips/m3821.py:525`, `simulator_cpp.py` |
| SPI NOR flash | 4 MiB (`0x400000` B, 32 Mbit), 4 KiB sector / 256 B page; part number `UNKNOWN` (expected W25Q32/GD25Q32) | `[verified]` size; `[speculative]` part (`dossier.md §9`) |
| DRAM | Physical `0x00000000` (aliases: `0x00000000` kuseg, `0x80000000` KSEG0, `0xA0000000` KSEG1). Physical size `UNKNOWN` (commonly 64 MiB / 512 Mbit DDR2 on H27; simulator defaults 128 MiB, 256 MiB for dual-CPU 256M boards, 32 MiB in `alisim_boot.py`). | `[verified]` simulator; `UNKNOWN` on real PCB |
| External EEPROM | None observed in image; probe I2C `0x50..0x57` on hardware to confirm | `UNKNOWN` (`soc-and-memory-map.md §5.2`) |
| Console UART | 16550 at `0xB8018300`, **115200 8E1** (even parity; loader prompt `c` or `d`) | `[verified]` `soc-and-memory-map.md §6`, `BRINGUP.md §4–5` |
| GPIO banks | Up to 5 banks × 32 pins = 160 pins (SDK: `GPIO_GROUP_MAX 5`, `GPIO_PORT_MAX 159`): DO at `0x054, 0x0D4, 0x0F4, 0x354, 0x454` (+ legacy bank `0x0E8`); `DI = DO - 4`, `DIR = DO + 4` | `[verified]` `tm1650_decoder.py:29-34`, `soc-and-memory-map.md §4` |
| Tuner / Demod | On C3503C: internal S3501-class DVB-S2 demod (`NIM_S3505_0`) at **`0xB804C000`**; HW102 overlay uses ALi `M3031` tuner at I2C `0x20` (32 decimal). Real H27 PCB tuner `UNKNOWN`. | `[verified]` simulator (`chips/c3503.py:24`, `hw102_workaround.py:118`); `UNKNOWN` on PCB |
| Front-panel LED/Keys | Custom FW targets WCH CH455 (4-digit 7-seg + key scan, 2-wire SCL/SDA; `0x48` sys, `0x68/6A/6C/6E` digits, `0x4F` key read) via unverified MMIO mailbox `0xB8070004` (`(cmd<<8)|data`). Real board wiring `UNKNOWN`. | `[verified]` WCH protocol; `[speculative]` MMIO bridge (`BRINGUP.md §2`) |
| USB Wi-Fi | Platform reports RT5370-class USB dongle; **not in custom FW**, **not emulated by AliSimulator** (AliSimulator provides optional USB **RNDIS** Ethernet instead) | `[inferred]` platform; `[verified]` absence in tree |
| Second CPU (SEE) | **Absent** on C3503C/D/C3507 (single CPU; `see.run_program = False`) | `[verified]` `chips/c3503.py:30-35, 207` |

### 2.1 Bootloader Strap Registers Observed in Static Disassembly (`soc-and-memory-map.md §4`)

| Address | Uses | Observed Bit Tests | Meaning | Confidence |
|---|---:|---|---|---|
| `0xB8000000` | 113 | `lw; >>16` vs `0x3505/0x3503/0x3603/0x3701/0x3821` | SoC chip ID | `[verified]` |
| `0xB8000070` | 27 | `[6:4]`, `[8:7]` (4-way CPU clk), `[10:8]` (8-way clk), `[15:12]==0xB` (board strap), `[17:16]` (bus/PLL), `[18]` (NAND/NOR), `[26:25]` | Boot/clock strap register | `[verified]` bits / `[inferred]` meaning |
| `0xB8000074` | 11 | clear bit 18 (`&0xFFFBFFFF`), set bit 30 (`1<<30`) | Reset-source / boot-type latch (`wdt_reboot_from_nor`) | `[verified]` |
| `0xB8000078` | 1 | `>>20 & 3` | Bus/timing strap | `[inferred]` |
| `0xB800007C` | 4 | `>>26 & 3`, `>>26 & 7` | DRAM/flash strap | `[inferred]` |
| `0xB8000098` | 1 | `(v>>24) & 0xF` → `2..10` | **Conflict:** DRAM size strap vs SPI controller `SF_INS..SF_CFG` | `[inferred]` / `[verified]` conflict |
| `0xB8000104` / `0xB8001004` | 1/2 | bit 28 (`0x10000000`) | PLL / clock control | `[inferred]` |
| `0xB8000480` | 2 | test bit 13 (`0x2000`) | PLL lock / ready | `[inferred]` |
| `0xB8018300` | 6 | 16550 UART0 | Console UART | `[verified]` |
| `0xB8018500` | 4 | writes `0xFFFFF000`, trigger `+4 = 0x67` | Watchdog / reset | `[verified]` |
| `0xB802E000` / `0xB802E098` | 3/6 | SPI flash controller / stream + DMA | SoC SPI / PHY block | `[verified]` in sim |
| `0xB803E000..0xB803E090` | ~15 | DDR controller / PHY training | DDR training | `[verified]` in sim |
| `0xB8041008`, `0xB80420xx` | 1/6 | `0x42000` = OTP controller (1 KiB) | OTP / SEE window | `[verified]` in sim |
| `0xB805C054..0xB805C057` | 29 | byte accesses | eFuse / OTP or ADC trim | `[inferred]` |

---

## 3. Memory Map (Physical / KSEG0 / KSEG1 / Boot / Vendor / Custom FW)

`[verified — simulator.py:504-574, chips/m3821.py:59-62, FINAL_MEMORY_MAP.csv, linker.ld]`

| Region | Physical | KSEG0 (Cached) | KSEG1 (Uncached) | Size | Notes |
|---|---|---|---|---:|---|
| Shared RAM (low window) | `0x00000000` | `0x80000000` | `0xA0000000` | 128 MiB default (up to `0x0F000000` = 240 MiB before remap) | Also mapped at kuseg `0x00000000` (1:1). |
| Upper RAM (256M boards only) | `0x0F000000` | `0x8F000000` | `0xAF000000` | 16 MiB (`0x01000000`) | Enabled via `0xB8000220` bit 24 (`REMAP_BIT`); unmaps `0x0F000000` flash mirror. |
| Cache-as-RAM (XIP bootloaders) | `0x0FFF8000` | `0x8FFF8000` | — | 32 KiB (`0x8000`) | M3503 / XIP M3821 pre-DDR stack overlay; restores flash bytes once SP leaves range. |
| Flash mirror #1 (ALi window) | `0x0F000000..0x0FFFFFFF` | `0x8F000000..0x8FFFFFFF` | `0xAF000000..0xAFFFFFFF` | 16 MiB window (`SYS_FLASH_BASE_ADDR = 0xAFC00000`) | Read-only; stores trigger SPI write-protect fault hook. |
| MMIO peripheral window | `0x18000000..0x18FFFFFF` | `0x98000000..0x98FFFFFF` | `0xB8000000..0xB8FFFFFF` | 16 MiB (`0x01000000`) | Shared byte buffer; CPU traps on flagged offsets. |
| Flash mirror #2 (MIPS reset) | `0x1F000000..0x1FFFFFFF` | `0x9F000000..0x9FFFFFFF` | `0xBF000000..0xBFFFFFFF` | 16 MiB window (reset vector `0xBFC00000`) | For >4 MiB flash, segment `n` sits at `0x..C00000 - n*0x400000` (`_flash_offset`). |
| Boot SRAM (M3821/C3505/C3503) | `0x1FE00000` | `0x9FE00000` | `0xBFE00000` | 1 MiB (`0x100000`) | Boot ROM host-copies ROM `[0..0x60000)` here; entry `PC = 0x9FE00800`, `SP = 0x9FE07F00` (C3503). |

### 3.1 Multi-Segment Flash Mapping Formula (`simulator.py:3080-3092`)

```python
rel = address & 0x00FFFFFF
seg = (0xC00000 - (rel & 0xC00000)) >> 22
flash_offset = ((seg << 22) | (rel & 0x3FFFFF)) % rom_size
```
- For 4 MiB flash (`rom_size = 0x400000`): simplifies to `address % 0x400000`.
- For 8/16 MiB flash: offset 0 is at `0xAFC00000`, segment 1 (`0x400000..`) at `0xAF800000`, segment 2 at `0xAF400000`, segment 3 at `0xAF000000`.

### 3.2 Vendor Runtime RAM Map (`dump202611220912.abs`, Report 5 `FINAL_MEMORY_MAP.csv`)

- Bootloader stage-2 `HEAD` load address: `0xA1000000` (KSEG0 `0x81000000`, length `0x1F7F8`, `HEAD` record at file offset `0x258`).
- LZMA #1 (`maincode`): hook entry `0x810176D0`, input `0x8103F00D` (raw 2,728,692 B) → output **`0x80000200..0x80952318`** (9,773,336 B), return `RA = 0x810050E0`.
- Maincode handover: `PC = 0x80000200`, `SP = 0x81021540`, `RA = 0x81001BC8`, `GP = 0x81023DDC`. First 896 callbacks are NOPs; first non-NOP at `0x80001000`.
- Zero-store loop (`0x80001220..0x8000123C`): clears `0x80952318..0x80D4B278` (1,041,368 word callbacks). Second zero-store loop starts at `0x80D4C000` (`0x80338098`).
- LZMA #2 (`commondata`): hook `0x80090FB8`, input `0xAFC2108D` (raw 546 B) → output **`0x80D89000`** (13,778 B, SHA-256 `b05dacddf3890420d02bf52c67b85903ee5daadc98e57294bb268728aa59ac61`).
- LZMA #3 (nested OSD/language stream): hook `0x80090FB8`, input `0x8112D00D` (raw 72,208 B) → output **`0x8113F000`** (443,660 B, SHA-256 `2021e92921eec1216d221d43d4389807d1f72231c867201cbd0c6f777f4288d6`).
- Sampled vendor OSD bitmap (Phase 3): 1280×720, pitch 2560, ARGB1555, physical `0x018DEA80`.
- HW102 IR profile table in RAM: `0x8090D154` (14-byte records, profile `0x4040`).
- HW102 input-gate RAM word: `GP - 0x6E68` (cleared to `0` by legacy fallback only; normal path supplies OTP `0x1C0`).

### 3.3 Custom Firmware RAM Map (`ali_m3510c_fw/linker.ld`)

- `RAM_KSEG0`: `0x80000200` .. `0x81BFFFFF` (`28 MiB - 0x200`)
  - `.text` (`_start` asserted at `0x80000200`, `main` at `0x80000250` in build #0002, first word `0x40806000` = `mtc0 $zero, $12`)
  - `.rodata`, `.data` (`_gp = _data_start + 0x7FF0`), `.bss` (zeroed by `crt0.S`)
  - Stack: `_stack_top = 0x81BFFFF0` (initial `SP = 0x81BFFFE0`), `_stack_reserve = 64 KiB`, `_stack_limit = 0x81BEFFF0`
- `RAM_DMA`: `0x81C00000` .. `0x81FFFFFF` (4 MiB; uncached KSEG1 `0xA1C00000`, physical `0x01C00000`)
  - `.dma_buffers.osd`: `s_fb[720 * 576]` (`uint16_t`, **829,440 bytes = 810 KiB**) asserted at `0x81C00000`
  - `.dma_buffers.gma`: `s_gma_head[10]` (40 bytes = `0x28` B, 32-byte aligned) immediately after `s_fb`

---

## 4. File Formats & Container Behaviors

### 4.1 ALi `.abs` NCRC Chunked Flash Container (`4,194,304` B for 4 MiB)

`[verified — chips/base.py:69-88, tools/repack_ali_abs.py, abs_record_map.csv]`

Each chunk starts with a **128-byte (`0x80`) header** (note: `soc-and-memory-map.md` mentions the first 64 B fields; total header before payload is `0x80` B, CRC covers `[offset + 0x10, offset + 0x10 + length)`):

| Offset | Type | Endian | Field | Notes |
|---:|---|---|---|---|
| `+0x00` | `u32` | **Big** | `chunk_id` | Terminates chain if `0` or `0xFFFFFFFF`. Maincode has `chunk_id >> 16 == 0x01FE` (`0x01FE0101`). |
| `+0x04` | `u32` | **Big** | `length` | Byte count **starting at `+0x10`** (so record ends at `offset + 0x10 + length`; payload length = `length - 0x70`). |
| `+0x08` | `u32` | **Big** | `next_rel` (span) | Relative offset to next chunk (`0` = last chunk, except special boot fallback `length + 0x80`). |
| `+0x0C` | `u32` | **Big** | `crc` | Either ASCII `"NCRC"` (`0x4E435243`, sentinel skipping check) or **CRC-32/MPEG-2** (`poly 0x04C11DB7`, init `0xFFFFFFFF`, MSB-first, no reflect, no final XOR) over `image[offset+0x10 : offset+0x10+length]`. |
| `+0x10` | `char[16]` | — | `name` | NUL/`0xFF`-terminated Latin-1 (e.g. `bootloader`, `maincode`, `seecode`, `HDCPKey`, `userdb`). |
| `+0x20` | `char[16]` | — | `version` | NUL-terminated (used for chip family detection, e.g. `M3821b-0.1.0`, `M3507-`, `M3503---0.1.0`). |
| `+0x30` | `char[16]` | — | `date` | ASCII build date. |
| `+0x40..0x7F` | `u8[64]` | — | reserved / sub-header | Covered by CRC. |
| `+0x80..` | bytes | — | payload | For `maincode`: **LZMA-alone** stream (13-byte header: `prop` `u8`, `dict_size` `u32 LE`, `uncompressed_size` `u64 LE`, then raw LZMA stream). |

**Complete 13-chunk map of `vendor/dump202611220912.abs`** (`[verified — abs_record_map.csv]`):

| # | Offset | ID | Name | Version | `length` (+16) | End (excl.) | Next rel | Stored CRC | Status |
|---:|---|---|---|---:|---:|---:|---:|---|---|
| 0 | `0x000000` | `0x23010010` | `bootloader` | `1.0.0` | `0x0` | `0x000010` | `0x01FE00` | `NCRC` | sentinel |
| 1 | `0x01FE00` | `0x09F60100` | `HDCPKey` | `00000001` | `0x70` | `0x01FE80` | `0x000200` | `NCRC` | sentinel (secret!) |
| 2 | `0x020000` | `0x0BF40200` | `blcommondata` | `1.0.0` | `0x29F` | `0x0202AF` | `0x001000` | `0x6780D48D` | match |
| 3 | `0x021000` | `0x08F70300` | `commondata` | `030101FE.2608` | `0x29F` | `0x0212AF` | `0x001000` | `NCRC` | sentinel |
| 4 | `0x022000` | `0x01FE0101` | `maincode` | `03010121.5079` | `0x29A371` | `0x2BC381` | `0x2A3000` | `0x5BCD77FE` | match (LZMA) |
| 5 | `0x2C5000` | `0x54AB0100` | `osd_string` | `03010121.5079` | `0x11AC9` | `0x2D6AD9` | `0x01B000` | `0x199B47C4` | match |
| 6 | `0x2E0000` | `0x03FC0100` | `defaultdb` | `1.0.0` | `0x5410` | `0x2E5420` | `0x02FF80` | `NCRC` | sentinel |
| 7 | `0x30FF80` | `0x08F70400` | `Sys Data` | `03010121.4980` | `0xA8` | `0x310038` | `0x010080` | `NCRC` | sentinel |
| 8 | `0x320000` | `0x41BE0100` | `DefTurnRoundKey` | `1.0.0` | `0x2FE9` | `0x322FF9` | `0x003000` | `NCRC` | sentinel (keys!) |
| 9 | `0x323000` | `0x02FD0300` | `MenuBackground` | `1.0.0` | `0xCD09` | `0x32FD19` | `0x00CF80` | `0x2D06A3E5` | match |
| 10 | `0x32FF80` | `0x40BF0100` | `TurnRoundKey` | `1.0.0` | `0xC1A3` | `0x33C133` | `0x010080` | `NCRC` | sentinel (keys!) |
| 11 | `0x340000` | `0x02FD0100` | `Radioback` | `1.0.0` | `0xCD09` | `0x34CD19` | `0x00FF80` | `0xED000059` | match |
| 12 | `0x34FF80` | `0x04FB0100` | `userdb` | `1.0.0` | `0xB0070` | `0x400000` | `0x000000` | `NCRC` | sentinel |

- **Maincode LZMA-alone header (`0x22080`):** `prop = 0x6C` (`lc=0, lp=2, pb=2`), `dict_size = 0x800000` (8 MiB).
  - Vendor: `uncompressed = 9,773,336` B (`0x952118`), `len = 0x29A371`, `crc = 0x5BCD77FE`.
  - Build #0002: `uncompressed = 154,874` B (154,862 B firmware + 12 B `C3503C_SIM_MARKER`), `len = 0xDF99` (`57,241` B, compressed `57,129` B), `crc = 0x8B787514`.
- **`C3503C_SIM_MARKER` (12 bytes appended by `repack_ali_abs.py`):** `struct.pack("<III", 0x3C030001, 0x34630050, 0x10430004)` (`lui $v1,1; ori $v1,$v1,0x50; beq $v0,$v1,+4`) so `chips/c3503.py` selects variant `0xC000` instead of `0xD000`.
- **Vendor `userdb` record framing:** 31 records at `0x3E0000..0x3F6C00`, stride `0xD00` (3,328 B), magic `0x12345678`, ~870 UTF-16 strings; internal fields `UNKNOWN`.
- **CRC rewrite behavior in `C3505.start()`:** Unless `sim.keep_main_crc = True`, AliSimulator overwrites bytes `maincode_offset + 0x0C .. +0x0F` with `b"NCRC"` in RAM/ROM before booting! Always expose a strict-CRC toggle in Android.

### 4.2 Custom Flat Partition Layout (`hal_flash.h` / `pack_fw.py` — **INCOMPATIBLE** with Vendor NCRC!)

| Offset | Size | Partition | Rule |
|---|---:|---|---|
| `0x000000` | 128 KiB (`0x020000`) | `bootloader` | **NEVER written** by firmware or OTA |
| `0x020000` | 3.5 MiB (`0x380000`) | `maincode` | Raw flat binary; `pack_fw.py` **refuses** NCRC base images |
| `0x3A0000` | 128 KiB (`0x020000`) | `logo` | Boot logo |
| `0x3C0000` | 128 KiB (`0x020000`) | `defaultdb` | Factory database |
| `0x3E0000` | 64 KiB (`0x010000`) | `userdb A` | Ping-pong bank A |
| `0x3F0000` | 64 KiB (`0x010000`) | `userdb B` | Ping-pong bank B |

### 4.3 `ALIFW01` Custom OTA File (`FIRMWARE.BIN`, 36-byte LE header — `usb_ota_upgrade.h`)

`0..7`: `"ALIFW01\0"`, `8..11`: `u32 version` (`1`), `12..15`: `u32 payload_len`, `16..19`: `u32 payload_crc` (**IEEE 802.3**), `20..23`: `u32 build_date` (`YYYYMMDD`), `24..27`: `u32 header_crc` (IEEE 802.3 over `0..23`), `28..35`: `u8 reserved[8]`, `36..`: raw payload.

### 4.4 `ALIDB` Custom USB DB Backup (`USERDB.BIN`, 32-byte LE header — `usb_db_backup.h`)

`0..7`: `"ALIDB\0\0\0"`, `8..11`: `u32 version` (`1`), `12..15`: `u8 reserved[4]`, `16..19`: `u32 payload_len`, `20..23`: `u32 payload_crc` (IEEE 802.3), `24..27`: `u32 unix_time`, `28..31`: `u32 header_crc` (IEEE 802.3 over `0..27`), `32..`: `user_database_t` (**43,138 bytes**).

### 4.5 Custom `user_database_t` Binary Contract (`flash_db.h`, verified with `gcc sizeof`)

- `sizeof(sat_record_t) = 30 B` × `32` = `960 B`
- `sizeof(tp_record_t) = 8 B` × `256` = `2,048 B`
- `sizeof(channel_record_t) = 40 B` × `1,000` = `40,000 B`
- Header = `126 B` (`magic = 0x55AA5A5A`, `seq`, `version = 2`, counts, `last_channel`, `active_sat`, `wifi_ssid[33]`, `wifi_pass[65]`, `pin[4]`, `flags`, `scan_fta_only`, `reserved16`)
- Trailing `crc32` (IEEE 802.3) = `4 B`
- **Total `sizeof(user_database_t) = 43,138 B` (`0xA882`)** (asserted `<= 0xF000`).
- **Factory defaults (`flash_db.c:73-75`):** `Paksat 1R` (`38.0°E`, C 5150/5150, port 0), `AsiaSat 7` (`105.5°E`, C 5150/5150, port 1), `NSS 6/SES 8` (`95.0°E`, Ku 9750/10600, port 2); 0 TPs, 0 channels, PIN `0000`.
- **Dual CRC rule:** DB/backup/OTA use **IEEE 802.3 CRC32** (reflected, `0xEDB88320`, final XOR `0xFFFFFFFF`); `.abs` chunks & DVB PSI/SI sections use **MPEG-2 CRC32** (MSB-first, `0x04C11DB7`, no final XOR).

### 4.6 AliSimulator Sidecar JSON Schema (`<image>.abs.json` — `dump_catalog.py`)

**Image auto-load order (`dump_catalog.default_dump`):** `dumps/LATEST.txt` → highest `firmware_NNNN.abs` → `ali_m3510c_fw.abs` / `repacked.abs` / `firmware.abs` → first `.bin`/`.abs` in `dumps/` → fallback.  
**Sidecar resolution order:**
1. Explicit override (`set_override` / manual JSON selection)
2. Adjacent `<image_path>.json`
3. Hash match in `dumps/` index by exact **SHA-256** (64 hex), then **SHA-1** (40 hex)
4. Reusable `simulator.autoMatchFilename` profile (e.g. `ali_m3510c_fw.abs.json`, `repacked.abs.json`)
5. Built-in `hw102_workaround.bundled_sidecar_for_image()` (matches HW102 container SHA-1 or decompressed maincode SHA-256)
6. Fallback autodetect only (`SIDECAR_NONE`)

**Key fields:**
- `file`: filename string
- `device`: `brand`, `model`, `type`, `board`, `soc`, `family`, `chipId` (`"0x...."`, optional override), `demod`, `tuner`, `tunerModel` (`{"chip","address"[,"xtalHz","ifHz"]}`), `demodModel` (`{"chip","address"}`), `gpioI2c` (`{"scl":int,"sda":int}`), `gpioPullUps` (`[int,...]`), `otp` (`{"0x<off>":"<hex>"}`, within 1 KiB), `flash`, `panel`, `irCoding` (`"nec"|"ext00"|"necfirst"|"cmd"`)
- `image`: `kind`, `version`, `date`, `size`, `sha1`, `sha256` (optional), `layout`
- `source`: `url`, `site`, `author`, `date`, `login`, `note`
- `simulator`: `boots`, `application`, `display`, `panelText`, `note`, `autoMatchFilename` (optional), `nativeResolution` (`[w,h]`, e.g. `[720,576]`), `displayAspect` (`[w,h]`, e.g. `[4,3]`), `previewStretch` (`bool`, `true` for custom FW), `remoteReadyText` (`"[boot] init complete"` — queues clicks until seen on UART!), `irKeyTable` (`{"<decimal_vkey>":"0xHHHH"}`), `irKeyNames` (`{"MENU":15,...}`)
- `desc`: non-empty array of strings

**Note on `flash_size_for(path)` (`simulator.py:82-88`):** `size = max(filesize - 0x10000, 1); rom_size = max(0x400000, next_pow2(size))` (ignores short trailer like 4-byte UART dump CRC; supports power-of-two sizes up to 16 MiB). `loadFile` pads shorter images with `0xFF` and truncates past `rom_size`.

---

## 5. AliSimulator Architecture & Supported Chip Families

### 5.1 Detection Order (`chips/__init__.py`)

Checked in order; first match wins (`M3801` is default fallback):

| Priority | Class | Inherits | Chip ID | Variant | Boot Mode | RAM | SEE (2nd CPU) | Extra Notes |
|---:|---|---|---|---|---|---:|---|---|
| 1 | `M3821` | `ChipFamily` | `0x3821` | `0x0010` (M3822P) / `0x0001` (XIP) | Boot SRAM `0x9FE00800` or XIP `0xAFC00000`+CAR | 128 MiB | optional | `DdrTraining`, `SpiStream`, `DmaRings`, `Otp`, `Demodulator@0x4C000`, `DMX0@0x22000` (`pid_entries=True`) |
| 2 | `C3505` | `UpperRamMixin, M3821` | `0x3505` | `0x0000` | Boot SRAM `0x9FE00800` | 128 / 256 MiB | yes (`seecode`) | `SCB3@0x18D00`, `InternalDemod@0x28000`, `VideoEngine`, `VideoOutputM36F`, `CryptoEngine@0x34000`, `ReadyBits{0x301:1}` |
| 3 | **`C3503`** | **`C3505`** | **`0x3503`** (`0x3507` C3507) | **`0xC000`** (C3503C) / `0xD000` (C3503D) / `0x0000` (C3507) | **Boot SRAM `0x9FE00800`, `SP=0x9FE07F00`** | **128 MiB** | **NO** | **`InternalDemod@0x4C000`**, `OTP[0x210]=5<<20`, **GMA layer 0 enable keep-alive (`0xB8006300 |= 1`) for `0x3503`**, `ReadyBits{0x302:0x80, 0x80201:1, 0x80253:0x80}` |
| 4 | `M3503` | `UpperRamMixin, M3602` | `0x3503` | `0x0000` / `0x0001` (rev B) | XIP + `CacheAsRam` | 128 / 256 MiB | optional | `InternalDemod@0x28000`, `SCB3@0x18D00`, `CryptoEngine` |
| 5 | `M3602` | `ChipFamily` | `0x3602` (`0x3603` sidecar) | product bits `[11:8]` | XIP `0xAFC00000` | 128 MiB (mirrored) | M3601A/M3606 | `GeM3602@0xC000`, `DmaRings@0xF200`, `UsbHost@0x32000`, `ve_status=False` |
| 6 | `M3329` | `ChipFamily` | `0x3329` (`0x3101` C) | `0x00F0` | XIP / Parallel NOR (`ParallelNorFlash`) | 128 MiB | no | `IC 0x38/0x3C`, `IRC@0x1100` (line 7), `UART@0x1300/0x1400`, `OSD_M3327/C@0x41A0`, `GeM3602@0xE000` |
| 7 | `M3801` | `ChipFamily` | `0x3811` | `0x0000` | XIP `0xAFC00000` | 128 MiB | no | `Demodulator@0x3E000`, `RTC@0x18A00`, `gma_ycbcr_bit=1<<19`, `gma_head_matrix=True` |

### 5.2 C3503C Specific Policies & Quirks (`chips/c3503.py` & `hw102_workaround.py`)

1. **Detection:** Bootloader has `NOP` at `0x800` and `LUI` of `0x9FE0`/`0x9FE1`/`0xBFE0` in `0x804..0x80C`; version != `M3821`; no `seecode` chunk; has `maincode` chunk (`0x01FE`). Variant is `0xC000` iff decompressed `maincode` contains `C3503C_GUARD` (`0x3C030001, 0x34630050, 0x10430004`).
2. **Initial SP:** Bootloader does not set `$sp`; `start()` sets `SP = 0x9FE07F00`.
3. **OTP `0x210` injection:** If blank (`0`), simulator sets `OTP[0x210..0x213] = (5 << 20)` LE (`00 00 50 00`) so vendor background task sees DVB-S2 product capability.
4. **HW102 OTP `0x1C0` injection (vendor build 5079 & P1 only):** `0x1C0 = "15e857a6be62471248a852a3e886b8ed"` (emulator-only synthetic value, not hardware-dumped) prevents input-gate lockout; optional legacy RAM fallback clears `*(u32*)(GP - 0x6E68) = 0`.
5. **Ring oscillator delay (`0xB8000302`):** Must read `0x80` (`128`), otherwise vendor bootloader divides by zero (`TEQ`, trap 7).
6. **GMA layer-0 keep-alive (`0xB8006300`):** Writes for chip ID `0x3503` (NOT `0x3507`) return `value | 1` so layer 0 stays enabled.
7. **C3507 alternate IC layout:** `0xB8080000` chip ID mirror, IC status `0x81080` / enable `0x81040`, GE line 76, IRC line 12, VPO line 68, VE line 72, EHCI line 33, SCB0..3 lines `20/21/25/26`.

---

## 6. Complete MMIO Register & Interrupt Line Map

All offsets relative to `0xB8000000` (physical `0x18000000`).  
Standard MIPS OS IRQ mapping: `OS_IRQ = ic_line + 8`. Standard IC feeds CP0 `Cause.IP3`. CP0 Timer (`Count == Compare`) feeds `Cause.TI / IP7`.

### 6.1 AliSimulator Modeled Peripherals

| Block | Base (`0xB8000000 +`) | IC Line (Std / C3507) | Key Registers & Behavior | Source File |
|---|---|---|---|---|
| **Chip ID** | `0x0000` (RO) | — | `[31:16]` chip ID, `[15:0]` variant/rev. Writes ignored. | `chips/base.py` |
| **Interrupt Controller (Main)** | `0x0030` status (8 B), `0x0038` enable (8 B) | feeds IP3 | Up to 64+ lines (`ic_lines_`, `ic_lines_hi_`). M3329: `0x38`/`0x3C`. C3507: `0x81080`/`0x81040`. | `simulator.py`, `alicore.h` |
| **Interrupt Controller (SEE)** | `0x40030` | SEE IP3 | Dual-CPU second core IC; doorbells lines 62/63 (`+0x36` on old chips). | `chips/see.py` |
| **GPIO Banks 0..4 (+legacy)** | DO: `0x054, 0x0D4, 0x0F4, 0x354, 0x454` (`0x0E8`) | — | `DI = DO - 4`, `DIR = DO + 4`. 32 pins/bank (0..159). Input reads high if pulled up (`gpioPullUps`) or panel ACK pulls SDA low. | `tm1650_decoder.py:29` |
| **SPI Flash (Legacy)** | `0x00098` & `0x2E098` (mirrored) | — | `+0 SF_INS` (init `0x03`), `+1 SF_FMT` (`0x0D`), `+2 SF_DUM`, `+3 SF_CFG`. Supports `0x01,0x02,0x03,0x04,0x05,0x06,0x0B,0x20,0x32,0x3B,0x52,0x60,0x6B,0x90,0x9F,0xAB,0xAD,0xBB,0xC7,0xD8,0xEB`. Default JEDEC `[0xEF, 0x40, log2(rom_size)]` (`0xEF4016` for 4 MiB). | `simulator.py:618, 2850` |
| **SPI Stream + DMA (M3821+)** | `0x2E000` | — | `+0xC8` bits `[26:25]` stream mode (flash window = byte stream); DMA: `+0x58` RAM addr, `+0x60` len, `+0x64` ctrl (`0x80`=write), `+0xA0` status bit 0 (W1C). | `chips/m3821.py:160` |
| **SEE / Upper-DDR Control** | `0x00200..0x00280` | 62 / 63 | `+0x200` start/mailbox, `+0x20C` started flag, `+0x220` bit 1 = SEE run, bit 24 = 256M upper-DDR remap, `+0x280` park address. | `chips/see.py`, `chips/base.py` |
| **PLL / Ring Osc Ready** | `0x00300`, `0x00633` | — | `0x301` bit 0 (C3505), `0x302=0x80` (C3503 ring osc count), `0x633` bit 7 (M3821 PLL). | `c3503.py`, `c3505.py`, `m3821.py` |
| **Audio PCM Ring Mirror** | `0x02038` → `0x0203A` | — | 2-byte read pointer automatically mirrors write pointer. | `chips/m3821.py:409,544` |
| **Video Engine (MPEG)** | `0x04200` (`+0x28/+0x88` status) | 1 (C3503: 0 / C3507: 72) | Decodes MPEG-2 I-frame boot logos. | `video_m36.py` |
| **OSD M3327/C (M3329)** | `0x041A0..0x041D4` | — | 2 layers, palette ports `0x41AC`/`0x41C8`. | `gma_capture.py:49` |
| **VPO / DEO (Video Out)** | `0x06000` (`DE_LIST` `0x6080..0x60B0`) | VPO: 2 (68), DEO: 15 | Field interrupts; newer FXDE graphics layers G0 `0x6900`, G1 `0x6A00`, VSD0 `0x6B00`. | `video_m36.py`, `gma_capture.py:60` |
| **GMA Layers 0 & 1** | **`0x06300`/`0x06304`** (L0), `0x06380`/`0x06384` (L1) | — | `+0` enable (bit 0; C3503 forces set; M3801 bit 19 = YCbCr), `+4` physical address of chained `0x28`-byte region head (`0x280` on rev-1 S3811 with YCbCr matrix at `+0x240`). | `gma_capture.py:96` |
| **GE_M36F (2D Blitter)** | `0x0A000` (`+0x04` cmd, `+0x08` status) | 4 / 76 | Direct IO & command-list (`0x02/0x82`, `0x81`) 2D engine operating directly on shared RAM (`alicore_gfx.h` accelerated). | `ge_m36f.py` |
| **GE_M3602 (Legacy 2D)** | `0x0C000` (M3329E: `0x0E000`) | — | M3602 / M3329E graphics engine. | `ge_m3602.py` |
| **DMA Rings (8-ch)** | `0x0F000` (M36xx: `0x0F200`) | — | 16-byte descriptors; instant copy on write index update (`+0x28+ch`); `+0x4B` bit 0 self-clearing reset. Optional `00 00 01 xx` start-code scan. | `chips/m3821.py:285` |
| **M6303 IR Receiver (IRC)** | **`0x18100`** (M3329: `0x01100`) | **19 / 12** (M3329: 7) | `+0` `IRCCFG` (`0x83` = run, 8 µs tick), `+1` FIFO byte count (max `0x7F`), `+6` IER (bit 0 RX, bit 1 timeout), `+7` ISR (W1C; bit 1 set on frame load), `+8` RLC FIFO data (read-to-pop: bit 7 = level, bits `[6:0]` = ticks × 8 µs). Min gap `0.25 s` vtime. | `simulator.py:2430`, `ir_remote.py` |
| **Hardware I2C (SCB0..3)** | `0x18200`, `0x18700`, `0x18B00`, `0x18D00` | `18, 25, 26, 43` / `20, 21, 25, 26` | Hosts `tuners.py` & `demods.py` slaves. `0x18D02` also in `_SELF_COMPLETING`. | `i2c_scb.py` |
| **UART0 (16550)** | **`0x18300`** (M3329: `0x1300/0x1400`) | one-shot RX IRQ | `+0` THR/RBR, `+1` IER, `+2` IIR/FCR, `+3` LCR, `+5` LSR (byte! init `0x60` = THRE\|TEMT, bit 0 = DR). | `simulator.py:576, 586` |
| **Watchdog (`dog_m3327e`)** | `0x18500` (8 B, opt-in) | — | `+0` u32 counter, `+4` ctrl (bit 2 enable). Memory clock default 27 MHz / `2^(5+n)`. | `watchdog.py` |
| **Smart Card (SMC)** | `0x18800` / `0x18900` | 12 | ISO-7816 SMC stub/model. | `smc_m36.py` |
| **RTC** | `0x18A00` (`0x18F00` rev>1) | 30 (alarm unmodelled) | `+0` load (bit 31), `+4` running packed date/time driven by vtime. | `rtc_m36.py` |
| **DMX0 / DMX1 (TS Demux)** | `0x22000` / `0x24000` (`0x12000`) | 7 | 48 PID filters, united/divided 188-byte packet ring DMA (`+0xC0`), fed by `transport_stream.py` synthetic mux. | `dmx_m36.py` |
| **Internal Demod (M3503/C3505)** | `0x28000` | — | S3501 core, ID `0x350100C0` at `+0xA3..0xA6` and `+0x140..0x143`, lock reg `+0x04` bits `[5:0]`. | `chips/m3503.py` |
| **HDMI TX DDC (M3821+)** | `0x2A06F` | — | Bit 4 self-clearing (`_SELF_COMPLETING`). | `chips/m3821.py:552` |
| **Ethernet MAC** | `0x2C000` | — | `+0` bit 3 soft reset self-clears; `+0x7C` MDIO start / `+0x82` data. | `simulator.py:607` |
| **USB 2.0 Host (`hc_s3602`)** | `0x32000` (`0x32400`) | 29 | Supports `VirtualStick`, `VirtualKeyboard`, `VirtualMouse`, `VirtualHub`, `VirtualModem`, `VirtualRNDISAdapter`. | `usb_host.py` |
| **Crypto Engine + TRNG** | `0x34000`, TRNG `0x34400` | — | DMA/SHA engine (`+0x80..0xE0`). | `crypto_engine.py`, `see.py` |
| **EHCI Host (C3503/5/7)** | `0x3A000` (`CAP +0x100`, 3 ports) | 36 / 33 | Used for virtual FAT12/16/32 USB stick + optional Virtual RNDIS Ethernet (`VID 0x1209 / PID 0x0005`, MAC `02:41:4C:49:53:02`, lease `192.168.225.100/24`, gw/DNS `192.168.225.1`). | `ehci_host.py`, `virtual_network.py`, `host_network.py` |
| **DDR PHY Training** | `0x3E08C`, `0x3E090..0x3E10F` | — | Returns `0xC0000040` locked + 4 lanes × 8 words test patterns. (On M3801, `0x3E000` is internal DVB-T demod.) | `chips/m3821.py:114` |
| **OTP Controller** | `0x42000` (1 KiB array) | — | `+0x04` byte addr, `+0x08` write byte, `+0x0C` cmd (`0x100` read u32 to `+0x18`, `0x001` OR-burn byte), `+0x10` busy (0), `+0x14` result (0). | `chips/m3821.py:428` |
| **Internal Demod (C3503/M3821)** | **`0x4C000`** | — | C3503: S3501 DVB-S2 core. M3821: DVB-T/T2 lock regs (`+0x1D, +0x67, +0x11D, +0x11E`). | `chips/c3503.py:61`, `m3821.py:472` |

### 6.2 Custom Firmware (`ali_m3510c_fw`) Driver MMIO Map — Including Unverified / Divergent Bases!

| Custom Driver | Base Address | Status vs AliSimulator |
|---|---|---|
| `hal_ali3510c.h` (SoC ID / Straps) | `0xB8000000` / `+0x70` | **Matches** AliSimulator & vendor SDK `[verified]` |
| `hal_ali3510c.h` (UART0) | `0xB8018300` (`+0x00` data, `+0x05` byte LSR) | **Matches** AliSimulator `[verified]` |
| `hal_ali3510c.h` (WDT) | `0xB8018500` (`0xFFFFF000`) / `+0x04` (`0x67`) | **Matches** AliSimulator & vendor SDK `[verified]` |
| `hal_osd.h` (GMA Layer 0) | `0xB8006300` ctrl, `0xB8006304` head (`0x28` B in DMA RAM) | **Matches** AliSimulator C3503 `[verified in sim]` |
| `driver_ir.h` (M6303 IRC) | `0xB8018100` (`+0` cfg `0x83`, `+1` count, `+6` IER, `+7` ACK, `+8` RLC) | **Matches** AliSimulator `[verified in sim]` *(note: `main.c` doc comment still says `0xB8080004/8` — stale!)* |
| `hal_flash.c` (SPI ctrl) | `0xB8000098` (`+0 cfg, +4 addr, +8 data, +C stat`) | **MISMATCH!** Real/AliSimulator SPI is 4 bytes `SF_INS/FMT/DUM/CFG` at `0x98..0x9B` + memory-mapped window; so `flash_init()` gets JEDEC `0x00000000` (WARN). |
| `hal_tuner.h` (Demod/LNB) | `0xB8003000` (`+0..+0x20`) | **MISMATCH** with AliSimulator C3503 (`0xB804C000`). Placeholder; fails closed ("no lock"). |
| `hal_demux.h` (Demux) | `0xB8004000` (`+0 lvl, +4 data, +8 ctrl, +40 PIDs, +C0 en`) | **MISMATCH** with AliSimulator (`0xB8022000`). Placeholder. |
| `hal_av_dec.h` (A/V dec) | `0xB8006000` (`+0..+0x20`) | **Placeholder** (no video engine writes match AliSimulator `0x04200`). |
| `driver_ch455.h` (LED/Keys) | `0xB8070000` (`+0x04` mailbox `(cmd<<8)|data`) | **Not modeled** in AliSimulator (AliSimulator watches GPIO bit-bang). Produces front-panel WARN. Optional fallback `-DCH455_TRANSPORT_GPIO=1` bit-bangs `0xB802E000`. |

> **Android Simulator Bonus:** If your Android simulator wants to drive the custom firmware's front-panel LED immediately (showing `"BOOT"`, `"----"`, `"MENU"`), adding a 5-line optional MMIO observer on `0xB8070004` decoding `cmd = (val >> 8) & 0xFF`, `data = val & 0xFF` (`0x48` sys, `0x68/6A/6C/6E` DIG0..3) will light up the 4-digit LED for `ali_m3510c_fw` while preserving standard GPIO-bit-bang panel decoders for all 107 vendor boxes! (Label it clearly as a custom-FW mailbox hypothesis.)

---

## 7. Display & Graphics Engine Formats (`gma_capture.py`, `ge_m36f.py`, `hal_osd.c`)

### 7.1 GMA Region Head (`0x28` bytes = 10 × `uint32_t LE`)

| Word | Offset | Fields | Custom FW Value (`hal_osd.c:60-69`) |
|---:|---|---|---|
| `w[0]` | `+0x00` | `b0` enable, `b4..7` pixel fmt (`0x05`=ARGB1555, `0x01`=ARGB8888, `0x03`=ARGB4444, `0x06`=RGB565, `0x0C`=CLUT8, `0x0A`=CLUT4), `b10` has_palette, `b24..31` signature `0xAA` | `0xAA000051` |
| `w[1]` | `+0x04` | Palette physical address (256 × u32) | `0` |
| `w[2]` | `+0x08` | `x_start \| (x_end << 16)` (11-bit each) | `(719 << 16)` |
| `w[3]` | `+0x0C` | `y_start \| (y_end << 16)` | `(575 << 16)` |
| `w[4]` | `+0x10` | `bitmap_w \| (bitmap_h << 16)` | `720 \| (576 << 16)` |
| `w[5]` | `+0x14` | `b0..7` global alpha, `b8..11` pal alpha lvl, `b16..29` pitch in bytes | `0x0F \| (1440 << 16)` |
| `w[6]` | `+0x18` | Next head physical address (`0` or self = end of chain) | `0` |
| `w[7]` | `+0x1C` | Bitmap physical address | `0x01C00000` |
| `w[8..9]` | `+0x20..0x24` | Reserved | `0, 0` |

### 7.2 Custom FW Pixel Format & Preview Scaling

- **Native raster:** `720 × 576` **ARGB1555** little-endian (`1440` B/row, `829,440` B total): `bit 15 = A` (`1` = opaque, `0` = transparent), `bits 14:10 = R`, `bits 9:5 = G`, `bits 4:0 = B`. Expand 5→8 bit via `(c << 3) | (c >> 2)`.
- **Text grid:** 90 × 36 chars using 8×16 1-bpp font (`hal_osd_font.h`, generated from DejaVu Sans Mono Bold 13 pt via `tools/gen_font.py`).
- **TV Preview Canvas:** `1280 × 720` RGB.
- **`fit_to_canvas` scaling (`gma_capture.py:580-629`):** Nearest-neighbor resampling (preserves crisp pixel-font OSD edges).
  - If `simulator.previewStretch == true` (default for custom FW): stretch `rgb[:src_h, :src_w]` (`720×576`) across full `1280×720` canvas on **every** frame (boot splash, no-signal card, menus, sub-screens, dialogs, screenshots).
  - If `previewStretch == false`: preserve `displayAspect` (`4:3` → `960×720` centered with black side bars).
- **GE_M36F pixel formats (`ge_m36f.py:69-78`):** `0x00` RGB8888 (32), `0x01` ARGB8888 (32), `0x02` xRGB4444 (16), `0x03` ARGB4444 (16), `0x04` xRGB1555 (16), `0x05` ARGB1555 (16), `0x06` RGB565 (16), `0x08` CLUT2, `0x09` CLUT1, `0x0A` CLUT4, `0x0B/0x0C` CLUT8, `0x0E` ACLUT88, `0x10/0x13` YCbCr (32), `0x1C` A1, `0x1D` A8.

---

## 8. IR Remote Control Protocol, Codings & Key Tables

### 8.1 NEC Run-Length Encoding (`ir_remote.py:22-110`)

- Tick = `8 µs` (`IRCCFG = 0x83`). Each FIFO byte = `(level << 7) | ticks` (`ticks ∈ [1..127]`; split longer runs across consecutive bytes).
- **Active-low:** marks = `level 0`, spaces = `level 1`.
- Timings: leader mark `9000 µs`, leader space `4500 µs` (repeat space `2250 µs`), bit mark `560 µs`, `0` space `560 µs`, `1` space `1690 µs`, trailing stop mark `560 µs`. Custom FW tolerance = `±25%`.
- 4 bytes sent **LSB-first**: `[addr, addr2, cmd, ~cmd]`, where `addr2 = ~addr` (standard NEC) or `address_hi` (extended NEC).
- Frame delivery: Simulator pushes RLC bytes into `_irc_fifo` between slices when `IRCCFG & 0x80`, FIFO empty, ISR==0, and `vtime - last_vt >= 0.25 s`, then sets ISR bit 1 (`0x02`) and updates IC line.

### 8.2 The 4 `ir16` → NEC Coding Modes (`ir_remote.py:237-250`)

Given 16-bit table word `hi = ir16 >> 8`, `lo = ir16 & 0xFF`, `rev8(b)` = 8-bit bit-reversal:

| Coding | `address` | `command` | `address_hi` | Used by |
|---|---|---|---|---|
| `nec` | `~rev8(hi) & 0xFF` | `~rev8(lo) & 0xFF` | `None` (`~address`) | **Custom FW (`ali_m3510c_fw`)**, Globo, Opticum N2/N3 |
| `ext00` | `rev8(hi)` | `~rev8(lo) & 0xFF` | `rev8(hi)` | **Vendor HW102 (`dump202611220912.abs`)**, Ariva T650i/T750i/T760i, Strong, Comsat |
| `necfirst` | `rev8(hi)` | `~rev8(lo) & 0xFF` | `0xEC` if `hi==0x02` else `None` | Amiko, Edision, ESR-250, Openbox S16, X110p |
| `cmd` | `0x01` | `rev8(hi)` | `0xFC` | Legacy command-only tables |

### 8.3 Custom Firmware NEC Scancodes (`driver_ir.c:19-46`, standard NEC `addr = 0x00`, `~addr = 0xFF`)

**Verified spec keys (5 — sufficient to operate ALL 28 UI screens!):**
- `MENU` = `0x09` (VKEY 15, `0xFF6F`)
- `UP` = `0x40` (VKEY 12, `0xFFFD`)
- `DOWN` = `0x19` (VKEY 13, `0xFF67`)
- `OK` / `ENTER` = `0x44` (VKEY 14, `0xFFDD`)
- `EXIT` / `BACK` = `0x45` (VKEY 16, `0xFF5D`)

**Unverified starting-hypothesis keys (29 — `[speculative]`):**
`POWER=0x46` (17/`0xFF9D`), `LEFT=0x15` (10/`0xFF57`), `RIGHT=0x1C` (11/`0xFFC7`), `VOL+=0x42` (34/`0xFFBD`), `VOL-=0x43` (35/`0xFF3D`), `CH+=0x1A` (32/`0xFFA7`), `CH-=0x1E` (33/`0xFF87`), `MUTE=0x10` (18/`0xFFF7`), `INFO=0x18` (27/`0xFFE7`), `EPG=0x0C` (40/`0xFFCF`), `FAV=0x08` (43/`0xFFEF`), `SAT=0x1F` (44/`0xFF07`), `AUDIO=0x0E` (22/`0xFF8F`), `LIST=0x04` (49/`0xFFDF`), `TEXT=0x0F` (41/`0xFF0F`), `RED=0x48` (51/`0xFFED`), `GREEN=0x49` (52/`0xFF6D`), `YELLOW=0x4A` (53/`0xFFAD`), `BLUE=0x4B` (54/`0xFF2D`), `0=0x16` (`0xFF97`), `1=0x17` (`0xFF17`), `2=0x14` (`0xFFD7`), `3=0x1D` (`0xFF47`), `4=0x12` (`0xFFB7`), `5=0x13` (`0xFF37`), `6=0x3E` (`0xFF83`), `7=0x11` (`0xFF77`), `8=0x20` (`0xFFFB`), `9=0x21` (`0xFF7B`).

**Intentionally omitted GUI keys (not in `driver_ir.c`):** `TVRADIO`, `RECALL`, `PAGE+`, `PAGE-`, `SUBTITLE`.  
**Auto-repeat policy (`driver_ir.h:59`, `driver_ir.c:96`):** Only `UP/DOWN/LEFT/RIGHT/VOL±/CH±` repeat (`380 ms` initial delay, `130 ms` repeat rate).

### 8.4 Vendor HW102 Build-5079 Key Table (`hw102_workaround.py:39-52`, `irCoding = "ext00"`)

`{0:0x40FF, 1:0x407F, 2:0x40BF, 3:0x403F, 4:0x40DF, 5:0x405F, 6:0x409F, 7:0x401F, 8:0x40EF, 9:0x406F, 10:0x40F7, 11:0x4077, 12:0x402F, 13:0x408F, 14:0x404F, 15:0x40FD, 16:0x40BD, 19:0x40AF, 20:0x400F, 21:0x4027, 22:0x4047, 23:0x40CF, 24:0x40D5, 26:0x40A5, 29:0x407D, 36:0x4057, 37:0x40C7, 38:0x4007, 39:0x4087, 42:0x40A7, 43:0x4025, 44:0x4035, 45:0x4015, 46:0x405D, 49:0x40C5, 50:0x4097, 53:0x4097, 54:0x4017, 55:0x40E7, 56:0x4067, 60:0x40ED, 61:0x40D7, 63:0x4037, 65:0x409D, 66:0x40B7, 67:0x401D, 68:0x403D, 75:0x40E7, 82:0x40AD, 86:0x40DD}`

### 8.5 Control Ariva 53 Reference Key Table (`alisimulator/control_a53_ir_key_table.json`)

50 entries mapping decimal VKEY strings (`0..122`) to decimal 16-bit codes (`16391..16638`, i.e., `0x4007..0x40FE`).

### 8.6 Generic RAM Key-Table Scanner (`ir_remote.py:252-310`)

Scans first 32 MiB of RAM for longest contiguous run of 8-byte `struct ir_key_map_t` records:
- Modern Libcore: `(word0 & 0xFFFF) == 0x0011`, `ir16 = word0 >> 16`, `vkey = word1 < 0x100`.
- Legacy M3327/M3329: `(word0 >> 16) == 0x0101`, `ir16 = word0 & 0xFFFF`, `vkey = word1 < 0x100`.

### 8.7 `remoteReadyText` Boot Queuing (`tv_gui.py:588`)

Because `ali_m3510c_fw/main.c:437` calls `ir_flush()` at the end of Stage 1 splash, clicking `MENU` during boot gets discarded unless held. AliSimulator reads `simulator.remoteReadyText` (`"[boot] init complete"`) and holds queued remote presses until that substring appears in the UART stream. **Must be replicated on Android!**

---

## 9. LZMA / LZO1X HLE Signatures (`simulator.py:5494-5572`)

Running MIPS guest LZMA decompression in an interpreter takes tens of seconds to minutes. AliSimulator scans RAM/boot-SRAM code for **9 byte-pattern signatures** and intercepts them with host decompression:
1. `_LZMA_DECODE_SIG` (172 B, MIPS32, align 4)
2. `_LZMA_DECODE_O2_SIG` (156 B, MIPS32, align 4)
3. `_LZMA_DECODE_9_SIG` (116 B, MIPS32, align 4)
4. `_LZMA_DECODE_9B_SIG` (116 B, MIPS32, align 4)
5. `_LZMA_DECODE_M16_SIG` (108 B, MIPS16, align 2)
6. `_LZMA_DECODE_9_M16_SIG` (44 B, MIPS16, align 2)
7. `_LZMA_DECODE_9B_M16_SIG` (42 B, MIPS16, align 2)
8. `_LZO1X_DECODE_M16_SIG` (32 B, MIPS16, align 2 — native C++ helper `ali_lzo1x_decompress_safe` already in `alicore_api.cpp`!)
9. `_LZMA_DEC_TOBUF_M16_SIG` (36 B, MIPS16, align 2)

On Android, link **XZ Utils / LZMA SDK (`liblzma` or `LzmaDec.c`)** in C++ to handle the LZMA hooks natively inside JNI (hundreds of times faster than Python + no slow startup!).

---

## 10. Supported Front Panels, Tuners, Demods & Synthetic TS

- **Front-panel decoders (all 4 bit-banged chip decoders already accelerated natively inside `libalicore.so`!):**
  - `TM1650` / `FD650K` / `CH455` / `HD2015` (2-wire I2C bit-bang, `tm1650_decoder.py`)
  - `Lemontree EuP MCU` (2-wire I2C `0x28`, 8-byte CRC-16/XMODEM frames, 4-digit/8-char VFD, `lemontree_decoder.py`)
  - `TM1628` / `uPD16312` / `PT6312` / `PT6964` (3-wire CLK/DIO/STB, 7-seg & 14-seg VFD, `tm1628_decoder.py`)
  - `74HC164` shift register + 4-digit multiplexed strobes (`hc164_decoder.py`)
  - Direct GPIO keys (`gpio_keys.py`, active-low pulled high)
- **Tuner models (`tuners.py`, 15 chips):** `mxl603`, `mxl608`, `mxl5007t`, `mxl101sf`, `r820t`, `r836`, `r840`, `r850`, `r858`, `av2011`, `av2012`, `si2144`, `m3031`, `rda5815`, `rda5816`.
- **External demod models (`demods.py`, 5 chips):** `atbm7812`, `avl6762`, `avl6862`, `avl6862a`, `s3501`.
- **Synthetic DVB TS (`transport_stream.py`):** Generates PAT, PMT, SDT, NIT, EIT, TDT/TOT in 188-byte TS packets (`crc32_mpeg2`); default service `Service(0x0101, 0x0100, "AliSimulator TV", 0x0101, 0x0102)`.
- **Upstream test coverage:** 107 boxes / 173 images cataloged (104 boot to app+OSD; 2 stopped by unmodeled external security chip: Ariva 52E I2C `0x62` & Echolink EL-700 8051 XTEA MCU; 1 ARMv7-A out-of-scope: Amiko HD9265+ `M3759A`).

---

## 11. Custom Firmware (`ali_m3510c_fw`) Runtime Summary

- **Version:** `1.1.0`, freestanding C99, zero libc/heap/RTOS, zero FPU instructions (`-march=mips32r2 -mabi=32 -msoft-float -ffreestanding -nostdlib -fno-builtin -mno-abicalls -fno-pic -G 0 -mno-gpopt`).
- **Cooperative scheduler (`osal.h`, 12 slots max):**
  - `ir` — every `20 ms`
  - `demux` — every `10 ms`
  - `ui` — every `40 ms`
  - `health` — every `1000 ms`
- **Boot stages (`main.c`):**
  1. **Stage 1 (Boot Splash):** UART 115200 → CH455 `"BOOT"` → 720×576 OSD splash progress steps (`BOOT_STAGE_MS = 140 ms` each, `BOOT_READY_MS = 250 ms` at 100%) → clear OSD → `ir_flush()`.
  2. **Stage 2 (Live TV):** Tunes `last_channel` if DB populated, else centered `"No Signal / No Program Found"` card (LED `"----"`). Prints `[boot] init complete, ...`.
  3. **Stage 3 (Main Menu):** `MENU (0x09)` → 4-item overlay (*Installation*, *Setup Channel*, *Network Tools*, *USB*), LED `"MENU"`.
  4. **Stage 4 (Sub-Screens):** 28 `ui_screen_t` screens, depth-8 stack restoring parent cursor/scroll; destructive actions default focus to `NO`.
- **Expected UART output (build #0002):** `display ok`, `flash FAILED (continuing)` (JEDEC `0x00000000`), `database ok` (factory defaults), `remote/tuner/diseqc/demux/decoder ok`, `network FAILED (continuing)` (mock lwIP, no RT5370), `sat2ip ok` (SSDP port 1900, RTSP port 554, RTP PT 33, 7×188 = 1316 B/pkt), `[boot] init complete, no channels - awaiting MENU / scan`.
- **Acceptance pipeline (`alisim_full_check.py`, 9/9 stages in build #0002):**
  1. ELF entry-points (`0x80000200`)
  2. Sidecar schema validation (`nec`, 34 VKEYs / 36 names)
  3. Native guest entry callback (`PC=0x80000200`, RAM SHA-256 == flat `.bin`)
  4. `.abs` native boot (`C3503`, `0xC000`, `crc_strict=True`, 20M insns)
  5. Remote script (`09,19,40,44,45,45` — 6/6 keys consumed & redrawn)
  6. Nonzero final PC (`0x80003D74`)
  7. Bootloader LZMA decompression to `0x80000200`
  8. Packed payload identity (`154,874` B starting with `154,862` B build)
  9. Flat load-address boot (`10M` insns)
  - Sidecars: `display=OK` (`117,638` opaque px at boot), `uart=OK`, `flash=WARN`, `front-panel=WARN`.

---

## 12. C++ Native Core (`alisimulator/cpp/emulator/`) — Android NDK Readiness

`[verified — direct header/macro/code scan on 2026-12-06]`

| File | Lines | External Deps | `try`/`throw` | Inline ASM / x86 Intrinsics | Platform `#if` |
|---|---:|---|---:|---|---|
| `alicore.h` | 918 | Std C++17 only | 0 / 1 | 0 / 0 (`__builtin_expect`, `__builtin_unreachable`) | `#if defined(_MSC_VER)` |
| `alicore.cpp` | 2,687 | Std C++17 only | 0 / 4 | 0 / 0 | none |
| `alicore_api.cpp` | 878 | Std C++17 only | 1 / 0 | 0 / 0 | `#ifdef _WIN32` |
| `alicore_exec.cpp` | 3,171 | Std C++17 only | 5 / 13 | 0 / 0 | none |
| `alicore_fpu.cpp` | 433 | Std C++17 only | 0 / 0 | 0 / 0 | `#if defined(_MSC_VER)` |
| `alicore_gfx.h` | 1,697 | Std C++17 only | 0 / 0 | 0 / 0 | none |
| **Total** | **9,784** | **ZERO!** | **6 / 18** | **ZERO!** | **MSVC/`_WIN32` only** |

- **Critical NDK CMake flag:** **MUST compile with `-std=c++17 -O2 -fexceptions -fPIC`** (exceptions are used internally via `struct Fault` to abort faulting MIPS instructions!). Link `c++_shared` or `c++_static`.
- **82 `extern "C" ALI_API` exported functions** covering:
  - Lifecycle & memory: `ali_new`, `ali_free`, `ali_map_ptr`, `ali_map_alloc`, `ali_map_mmio`, `ali_unmap`, `ali_protect`, `ali_mem_read`, `ali_mem_write`, `ali_direct`, `ali_regions`, `ali_guest_read32`
  - Registers & CP0: `ali_reg_read`, `ali_reg_write`, `ali_reg_read_batch`, `ali_cp0_read`, `ali_cp0_write`, `ali_get`, `ali_set`
  - Execution & profiling: `ali_emu_start`, `ali_emu_stop`, `ali_run`, `ali_step_one`, `ali_set_breakpoints`, `ali_hook_add`, `ali_hook_del`, `ali_prof`, `ali_prof_top`
  - Device window & fast MMIO rules: `ali_set_device_window`, `ali_set_dev_flags`, `ali_set_dev_flags_list`, `ali_set_mmio_rules` (16 native `RULE_*` flags incl. `RULE_DEMOD`, `RULE_DDR_TRAINING`, `RULE_MIRROR`, `RULE_VPO_WRITE`, `RULE_TRNG_WRITE`, etc.), `ali_set_event_cb`
  - Timers, IRQ, Dual-CPU: `ali_set_count_ratio`, `ali_set_ic`, `ali_set_doorbell`, `ali_set_peer_core`, `ali_enter_interrupt`, `ali_timer_update`, `ali_timer_wait`, `ali_poke`
  - UART & SPI: `ali_uart_tx_callback`, `ali_uart_arm`, `ali_spi_config`, `ali_spi_get`, `ali_spi_set`, `ali_set_flash_cmd`
  - GPIO, I2C SCB & Front Panels: `ali_set_gpio_cb`, `ali_gpio_log`, `ali_gpio_watch`, `ali_gpio_di_config`, `ali_gpio_i2c_config/get`, `ali_scb_config/pull_tx/push_rx`, `ali_tm1650_config/set_key/get`, `ali_tm1628_config/set_key/get`, `ali_hc164_config/get`, `ali_lemontree_config/set_key/get`
  - Graphics & Compression: `ali_ge_config`, `ali_ge_regs`, `ali_ge_m36f_exec`, `ali_ge_m36f_run_list`, `ali_ge_m3602_run`, `ali_osd_pal`, `ali_gma_count_colours`, `ali_gma_diff_rgb`, `ali_gma_blend`, `ali_gma_scale_u8`, `ali_lzo1x_decompress_safe`, `ali_scan_code`
- **Speed & deterministic clock (`simulator_cpp.py`):** ~7× faster than Unicorn; `DEFAULT_IPS = 50,000,000`, `count_hz = 100,000,000` (ratio `2:1`), wait/idle/poll-loop skipping built in!
- **RAM budget warning for Android:** A single 128 MiB guest RAM + 16 MiB MMIO + 4–16 MiB flash + 1 MiB boot SRAM = **~150 MiB** native heap (256M dual-CPU boards = **~280 MiB**). Use `android:largeHeap="true"` or allocate guest buffers in native C++ `mmap(MAP_ANONYMOUS)` (not JVM heap!) so Android ART GC never sees them, and allow configurable 32 MiB mode for custom FW builds (`alisim_boot.py` uses 32 MiB!).

---

## 13. Recommended Android Simulator Architecture (Two Viable Paths)

| Option | Stack | Effort | Compatibility | Performance |
|---|---|---|---|---|
| **A. Native C++17 + JNI + Kotlin/Jetpack Compose (Recommended for production)** | Compile `alisimulator/cpp/emulator/*.cpp` + tiny `LzmaDec.c` + C++ machine harness (`C3503` first, then `M3821/C3505/M3503/M3602/M3801/M3329`) into `libalisim_android.so` (ABIs: `arm64-v8a`, `armeabi-v7a`, `x86_64`). Render `1280×720` via `ANativeWindow` / `SurfaceView` / `Bitmap` (`RGBA_8888` or `HardwareBuffer`). UI in Jetpack Compose / Views. | Medium (port Python peripheral orchestration `~2k–4k` LOC for C3503; more for all 7 families) | High (exact C++ core already proven on 107 boxes) | **Fastest** (~50M+ MIPS insns/s with idle skip; tiny APK ~3–6 MB; zero Python overhead) |
| **B. Chaquopy / Embedded Python + `libalicore.so` (Fastest MVP for all 107 boxes)** | Bundle `alisimulator/src/` (minus `tv_gui.py`/`gui_simulator.py` tkinter) via Chaquopy + NDK-compiled `libalicore.so` (`ALISIM_ENGINE=cpp`, avoiding Unicorn wheel issues on Android) + `numpy` + Kotlin UI consuming RGB frame buffer. | **Low** (reuses 100% of existing Python device models immediately) | **Full** (all 7 families, 15 tuners, 5 demods, EHCI, RNDIS, FAT stick, TS mux) | Good (hot CPU/GE/SPI/panel loops run in `libalicore.so`); larger APK (~30–50 MB for Python+NumPy) |

**Recommended MVP Feature Checklist for Android TV GUI (matching `tv_gui.py`):**
1. **File Picker (SAF `ACTION_OPEN_DOCUMENT`):** Load `.abs` / `.bin` (plus optional `.abs.json` sidecar) + bundled `firmware_0002.abs` + sidecar assets. Copy/cache to app storage and compute SHA-256/SHA-1 for sidecar auto-match.
2. **Toolbar / Settings Drawer:** Image selector, Chip Family (`Auto`, `M3821`, `C3505`, `C3503`, `M3503`, `M3602`, `M3329`, `M3801`), Sidecar (`Auto`, `None`, preset, custom), IR Coding (`Auto`, `nec`, `ext00`, `necfirst`, `cmd`), Strict Maincode CRC toggle (`keep_main_crc`), Preview Scaling (`Stretch 16:9` / `Aspect 4:3` / `Native`), Pace (`Fast` / `Realtime`), `Signal + TS` toggle, optional `Virtual USB Stick` (folder→FAT image), optional `Host Network RNDIS` (uses Android standard sockets with `INTERNET` permission — no root/VPN needed!), HW102 legacy gate bypass (off by default).
3. **TV Display Surface (`1280×720`):** Refresh every `0.5 s` (Fast GE) / `0.75 s` (Fast CPU OSD) / `1.5 s` (Realtime GE) / `3.0 s` (Realtime CPU OSD) or on dirty GMA commit; nearest-neighbor scaling (`FilterQuality.None` / `paint.isFilterBitmap = false`) so 8×16 OSD text stays sharp! Screenshot export to MediaStore.
4. **Virtual Touch Remote (`tv_gui.py:111-124`):**
   - 11 rows × 3 columns: `[POWER, MENU, EXIT]`, `[TV/R, ▲, RECALL]`, `[◀, OK, ▶]`, `[PG+, ▼, PG-]`, `[1, 2, 3]`, `[4, 5, 6]`, `[7, 8, 9]`, `[INFO, 0, EPG]`, `[CH+, VOL+, FAV]`, `[CH-, VOL-, MUTE]`, `[AUDIO, SUBT, TEXT]`
   - Colour bar: `RED (#C0392B)`, `GREEN (#27AE60)`, `YELLOW (#D4AC0D)`, `BLUE (#2471A3)`
   - Plus optional `SAT`, `LIST` buttons (mapped in custom FW sidecar!) and hardware keyboard/D-pad support (great for Android TV too!).
   - Hold queued keys with `"+N queued"` badge until `remoteReadyText` is seen on UART.
5. **Front-Panel 4-Digit 7-Segment LED + Panel Buttons:** Standard bit `0..6 = a..g`, bit `7 = DP` vector display (`SEG_POLYS` in `front_panel.py`).
6. **Live UART Console Tab:** Scrollable ANSI-stripped log + input line sending bytes via `setUartReceiveData`.
7. **Emulation Background Thread / Foreground Service:** Dedicated worker thread running bounded instruction slices (e.g., `5M` insns or `50 ms`), pausing cleanly on `onPause()` / stopping via `ali_emu_stop()` (lock-free stop flag!).
8. **Optional Debugger Mode (`gui_simulator.py` parity):** GPR/CP0 register view, MIPS32 + MIPS16e disassembler (`mips16_decoder.py`), breakpoints, single-step (`ali_step_one`), memory hex viewer.

---

## 14. Known Discrepancies, Stale Docs & Gotchas Found in the Repo

`[verified — cross-checked across repo files on 2026-12-06]`

1. **Report 1 chunk end bug:** `0x2BC3F1` erroneously added `0x70` twice; true vendor maincode end is **`0x2BC381`** (`0x22000 + 0x10 + 0x29A371`). (`FINAL_REPORT.md §5`).
2. **`dossier.md §5.1` 8-block vs 13-block table:** Earlier `analyze_abs.py` only scanned `NCRC` headers, merging 5 CRC-checked records (`blcommondata`, `maincode`, `osd_string`, `MenuBackground`, `Radioback`) into `commondata` and wrongly inferring `commondata` was encrypted/uncompressible. Actual `maincode` at `0x022000` **is** standard LZMA-alone (`lc=0, lp=2, pb=2`, dict 8 MiB). (`abs_record_map.csv`).
3. **`ali_m3510c_fw/main.c:8` stale comment:** Says `IR remote : 0xB8080004 (status) / 0xB8080008 (scancode)` and `ali_m3510c_fw/README.md:72` mentions the same, whereas actual code (`driver_ir.h:31-35`) uses **M6303 IRC at `0xB8018100`** (`+0x01` count, `+0x07` ACK, `+0x08` RLC).
4. **`AGENTS.md §6` stale entries:** Lists `ali_m3510c_fw/sim/` and `ali_m3510c_fw/docs/SIMULATOR.md`, neither of which exists in the current checkout (`False` on disk).
5. **Custom FW `hal_flash.c` vs AliSimulator SPI:** Custom FW uses 32-bit registers `0x98/0x9C/0xA0/0xA4`, whereas ALi/AliSimulator SPI uses byte registers `0x98..0x9B` (`SF_INS/FMT/DUM/CFG`) + memory-mapped window triggers (and `0x2E000` stream/DMA on M3821+).
6. **Default CRC patching in `C3505.start()`:** Silently replaces maincode's MPEG-2 CRC with `NCRC` unless `keep_main_crc = True`.
7. **Unverified physical hardware items:** Exact H27 silicon die (`0xB8000000 >> 16`), DRAM size, SPI NOR JEDEC part, external tuner IC, physical CH455 wiring/bridge, real handset scancodes beyond the 5 spec keys, and vendor RTOS/scheduler internals.
8. **Sensitive blocks in `vendor/dump202611220912.abs`:** Contains `HDCPKey` (`0x01FE00`), `DefTurnRoundKey` (`0x320000`), `TurnRoundKey` (`0x32FF80`), and third-party `userdb` (`0x34FF80`). **Do not embed the vendor dump inside a publicly distributed Android APK** — ship only the open custom `firmware_0002.abs` (Wait: note even repacked `.abs` preserves the vendor dump's bootloader & other chunks including `HDCPKey`/`TurnRoundKey`/`userdb`! Check licensing/redistribution before bundling any repacked `.abs` derived from `dump202611220912.abs` inside a public APK — instead let users pick `.abs` files or support direct flat `.bin` load at `0x80000200`!).
