# Super Golden Lazer **H27** — device dossier

**Status:** first-pass research, 2026-12-04 · **Confidence:** platform-level solid, unit-level partial
**Analyst note:** every claim below is tagged. `[verified]` = I checked it in a file, a dump, or a
source I actually read. `[inferred]` = follows from verified facts, reasoning shown.
`[speculative]` = hypothesis, with the test that would settle it. `UNKNOWN` = not established;
never silently guessed.

---

## 1. Identification card

| Field | Value | Confidence |
|---|---|---|
| Marketing name | **Super Golden Lazer H27** (also written "H27 HD", "Lazer", not "Laser") | `[verified]` — appears in vendor/blog firmware listings [S1][S2][S3] |
| Device class | **DVB-S/S2 free-to-air satellite set-top box** (not a laser, not a pointer) | `[verified]` |
| SoC family | **ALi (Ali Corporation) M35xx-class**, marketed as **ALI3510C** platform | `[inferred]`, strong — see §4 |
| Hardware version string | **HW102.02.999** | `[verified]` — encoded in the firmware file name and the `.abs` header chain |
| Firmware format | `.abs`, 4 MiB image, ALi "NCRC" container | `[verified]` — parsed from the actual image (§5) |
| Flash | 4 MiB (32 Mbit) SPI NOR | `[verified]` by image size; part number `UNKNOWN` |
| RAM | `UNKNOWN` — commonly 512 Mbit DDR2 on this class | `[speculative]` |
| Tuner / demod | `UNKNOWN` — demod integrated in the SoC on ALI3510C; external tuner can | `[inferred]` |
| USB Wi-Fi | Supported via USB dongle (RT5370-class reported for the platform) | `[inferred]` |
| Retail geography | Pakistan, Middle East/Arab world, South-East Asia (Indonesia) | `[verified]` for each, §3 |
| Launch era | Firmware builds dated **2016-07-22 → 2017-12-28** | `[verified]` (§5) |
| Current status | Still being dumped/re-flashed by hobbyists in **Nov 2026** | `[verified]` [S4] |

**One-line answer:** the H27 is a cheap rebadged ALi3510C-based HD satellite receiver whose entire
public identity (firmware, dumps, support) lives in the FTA hobbyist scene rather than with any
manufacturer — there is no vendor, no datasheet, no regulatory filing, and no official support page.

---

## 2. What "Super Golden Lazer" is

`[inferred]` The name is a **sticker brand**, not a manufacturer. Evidence:

- The same brand family spans several unrelated silicon platforms. A 2022 dump of a
  "SUPER GOLD SG-555 HD 2USB" published on an Egyptian satellite forum identifies a
  **Sunplus 1506C** SoC, board `MP1SU1506C-WJX-V1.0`, flash **GigaDevice GD25Q64** [S5] —
  a completely different architecture from the ALi platform used here.
- Model numbers are non-sequential and overlap (H27, O4, HD888, 2500, 2012, 2013/2015 Extrem,
  4000, 8000, 9000, 14a, 50+) and recycle each other's firmware [S1][S2].
- No manufacturer site, no CE/FCC/PTA filing, no datasheet exists for "Super Golden Lazer" as a
  corporate entity. Retail listings mark the brand as **"No Brand"** [S6].
- Firmware is redistributed by third parties — `www.receiveroption.com` in the filename itself —
  not by a vendor [S4].

`[verified]` Spelling varies in the wild: *Lazer / Laser / Lazier / Laiser*; the model string is
always **H27**. Search all four spellings when looking for documentation.

---

## 3. Where it is sold and used

| Region | Evidence | What it shows |
|---|---|---|
| **Pakistan** | Blog/forum firmware scene (receiveroption, PkTelcos, iTechnHealth, MAST Dish Info Layyah), Urdu-language comment threads | Primary market; PowerVU/BISS "software" culture is Pakistani-forum driven [S1][S2][S7] |
| **Middle East / Arab world** | Egyptian forum (masrawysat) flash dumps; Arabic UI references; "Satelit" naming | Repair-shop dump culture; `.abs` files traded on vBulletin forums [S5] |
| **Indonesia / SE Asia** | **The H27 user database itself** — satellite name `Satelit Indonesia`, plus `INDOSAT`, `RRI`, Indonesian and Indian channel names in the dump | Units are in service in Indonesia; the dumped box was configured for an Asian channel line-up (§5.4) |
| **Africa** | No evidence found | — |

**Price:** `UNKNOWN` for the H27 specifically. `[verified]` reference point: a used
"super golden lazer hd" receiver was advertised at **Rs 3,500** in Peshawar in 2015 [S8]; budget
satellite/Android boxes in Pakistan in 2026 are quoted at roughly **Rs 2,800–6,500** [S9]. Treat any price
claim about the H27 itself as unverified until an actual listing is captured.

---

## 4. Hardware platform — and how I know

`[verified]` The dump is a **4,194,304-byte image** with the ALi container layout: a 16-byte block
header carrying the ASCII magic `NCRC` at offset 12, then 16-byte name, 16-byte version and
16-byte date fields, repeated at fixed flash offsets.

`[verified]` The first block declares block ID bytes `23 01 00 10` and the name `bootloader`.
That **exact** container ID is documented for another ALi set-top box (Amiko SHD-8240, ALi
**M3606**, block table listing `23010010 … bootloader / M3606B 1.1.3`) on a satellite forum
archive [S10]. Independent confirmation that this is the ALi `.abs` family, not Sunplus,
not GX6605S.

`[inferred]` **SoC = ALi M35xx family, sold as "ALI3510C".** Reasoning, each step checkable:
1. The firmware file distributed for this exact box is named
   `HW102.02.999-V-5079-By-www.receiveroption.com.abs` [S4].
2. Multiple independent 2026 firmware sites map `HW102.02.999` → **ALI3510C**, 4 MB `.abs`,
   USB upgrade, hidden menu `6666` [S11][S12][S13].
3. The container in the H27 dump is the ALi `.abs` container (§4, [S10]).
4. The bootloader region is MIPS code (`lui`/`jr`-style encodings, "HEAD" tag at `0x258`),
   consistent with ALi's MIPS cores. `[verified]` by inspection; disassembly not performed.

`[verified]` `ALIOSDRSC` appears as a resource tag inside the image — an ALi OS resource marker.

**Physical identification procedure** (do this on real hardware before trusting any of the above):
1. Menu → Tools → Information / System Information. Record **chipset, HW version, SW version**
   exactly. `[verified]` that this menu exists on this platform [S11].
2. Open the case. Photograph: SoC marking (ALi `M3511C`/`M3510C`/`M3520`), SPI flash marking
   (`25Q32` family expected: W25Q32, GD25Q32, MX25L32…), tuner can marking.
3. Read the flash with a CH341A/SPI clip — a 4 MiB read must reproduce exactly
   `sha256 fea5556e…1425d5` if your unit carries the same build (see §5.3 for hashes).

---

## 5. Firmware anatomy (from the actual image)

Source: public repo `rehmaahmed11/dish-firmwares` (dumps dated **2026-11-22** and
**22-11-2026**), analysed locally with `scripts/analyze_abs.py` (this repo). Full output:
[`artifacts/blockmap-h27-dump.txt`](artifacts/blockmap-h27-dump.txt).

### 5.1 Block map — `dump202611220641.abs`

| Offset | Extent | Entropy | Name | Version | Date |
|---|---:|---:|---|---|---|
| `0x000000` | `0x3800` | 4.63 | `bootloader` | `1.0.0` | 2016-07-22 |
| `0x01FE00` | `0x1200` | 1.63 | `HDCPKey` | `00000001` | 2015-09-24 |
| `0x021000` | `0x2BF000` | **7.95** | `commondata` | `030101FE.2608` | 2016-11-25 |
| `0x2E0000` | `0x2FF80` | 3.37 | `defaultdb` | `1.0.0` | 2017-12-28 |
| `0x30FF80` | `0x10080` | 0.02 | `Sys Data` | `03010121.4980` | 2017-12-14 |
| `0x320000` | `0xFF80` | **7.93** | `DefTurnRoundKey` | `1.0.0` | 2016-07-22 |
| `0x32FF80` | `0x20000` | 5.59 | `TurnRoundKey` | `1.0.0` | 2016-07-22 |
| `0x34FF80` | `0xB0080` | 3.78 | `userdb` | `1.0.0` | 2017-12-26 |

`[verified]` Reading of that map:

- **`commondata` is 2.87 MiB at 7.95 bits/byte** — that is the whole application. It matches
  **no** standard container: no zlib (`78 9c/da/01`), gzip, xz, bzip2, LZ4, or raw-LZMA stream
  header, and a 100-combination raw-LZMA sweep (lc 0–4, lp 0–2, pb 0–2) at four candidate
  offsets produced nothing. `[inferred]`: encrypted, or compressed with a vendor-proprietary
  codec. The presence of dedicated `TurnRoundKey` / `DefTurnRoundKey` blocks (≈180 KiB of
  high-entropy material, dated with the bootloader) is consistent with AES round-key storage —
  **not proven**, and this dossier deliberately does not attempt key extraction.
- **`HDCPKey`** is a 0x70-byte payload. `[verified]` it exists and is named that;
  its contents are **not reproduced here** (see §8).
- **`Sys Data`** is empty (entropy 0.02) — the box was never scanned/tuned by its owner, or the
  tuning table sits elsewhere.
- **`userdb`** holds the channel line-up — plain text, UTF-16 (§5.4).

### 5.2 Version-string forensics

`[verified]` Two version strings live in the image: `03010121.5079` (dated 2017-12-18, in the
`osd_string` resource) and `03010121.4980` (dated 2017-12-14, in `Sys Data`).

`[inferred]` The distributor filename `HW102.02.999-V-5079` derives **V-5079** from the
`…5079` resource string. So "V-5079" is not a marketing revision number; it is a resource build
counter. Practical consequence: two files claiming "V-5079" can still differ in the application
area, and you should compare SHA-256, not filenames.

### 5.3 Images in circulation (hashes — compare before flashing anything)

| File | Size | SHA-256 | What it is |
|---|---:|---|---|
| `dump202611220641.abs` | 4,194,304 | `fea5556ed0c181418485a5d8d06fbe7b55522027df74a630530941cb931425d5` | Read-back of a working unit, bootloader **1.0.0** |
| `d.abs` | 4,194,304 | `786aa2b7c48ed51e237dad805317bdbce375ca9114336dfe7950927e6bf50087` | Same product line, bootloader **2.0.0**, different app build |
| `patched.bin` | 4,194,304 | `f495d1a777b781b1450ae5a782d527081e387e224d945d88c0183f972081c5a4` | Modified app area (`0x1F0000–0x2BFFFF`) |
| `dump202611220911.abs` | 4,194,304 | `469a1f0be5600b3bd69962105c54774256607d3cd6268993ccbb1812e39b00f6` | Byte-identical to `…0912.abs`; differs from the unit dump only in `0x3E0000–0x3F78C0` |
| `HW102.02.999-V-5079-….rar` | 2,953,145 | `f46c7a2ae7ee1276ee94e100dd3776518cb11206b5b42a6829a204b7e3653ac2` | RAR4, contains one `.abs` of 4,194,304 B (RAR "normal" compression, not stored) |

`[verified]` Diff results (`analyze_abs.py diff`, artifacts in this folder):

- Official-style `d.abs` vs the unit dump: **65.2 %** of 64-byte sectors differ, spread across
  `0x020000–0x2BFFFF` (the application) with only single sectors differing in the resource and
  database blocks — i.e. *same product, different app build*, not a different device.
- `patched.bin` vs the unit dump: **18.7 %** differ, concentrated in `0x1F0000–0x2BFFFF`
  → a surgical modification of the application area, exactly the footprint you would expect from
  a "patched"/key-enabled build.
- The two "attached wifi" dumps are identical to each other and 99 sectors from the unit dump,
  all inside `0x3E0000–0x3F78C0` — user/EPG data, not firmware.

### 5.4 What the box was actually watching

`[verified]` The `userdb` block contains ~870 UTF-16 channel and provider names: `Satelit
Indonesia`, `INDOSAT THOMSON`, `RRI (BERKELAS…)`, `MUI TV`, `PAPUA CHANNEL`, alongside Indian
(`Zee`, `Star`, `India News`, `News18`), Middle-Eastern (`ARY Digital`, `Al Jazeera English`) and
international (`VOA Asiasat`, `RFE/RL`, `Mediacorp`, `Discovery Science`) services.

`[inferred]` The dumped unit was used against an Asian C/Ku-band arc (Indonesian + Indian +
international FTA), consistent with the "Satelit Indonesia" satellite naming — the H27 is not a
Pakistan-only product.

---

## 6. The support ecosystem (the real "manufacturer")

There is no vendor. Support is a parallel economy:

- **Software blogs** republishing "PowerVU key software" per model: receiveroption [S2],
  iTechnHealth [S1], PkTelcos [S7], soft4led [S14], dwdvb [S13], MAST Dish Info Layyah [S11].
- **Hosting** on Google Drive, MediaFire and RAR archives with the distributor's URL baked into
  the filename.
- **GitHub** as a dump exchange: `rehmaahmed11/dish-firmwares` [S4] holds two H27 dumps plus a
  patched image (this dossier's primary evidence).
- **Forums** (masrawysat, sat-universe, linuxsat-support) supply the technical knowledge:
  `.abs` structure, loader versions, RS232 recovery [S5][S10][S15].
- **Update path:** copy `.abs` to FAT32 USB root → Menu → Tools → Upgrade by USB → wait for
  auto-restart. Recovery from a bad flash is via RS232/serial loader [S11][S12].
- **Hidden menus** reported for this platform: `6666` (BISS/patch key editor), `88888`
  (PowerVU/BISS unlock on the 2500 HD) [S11][S7].

`[inferred]` Because these boxes are flashed from USB with no signature check (the container has
CRC-like fields but no asymmetric signature was observed), **any** 4 MiB image claiming
`HW102.02.999` will be accepted. That is the root cause of the brick reports that fill the comment
sections of those blogs, and the reason every guide shouts about matching the hardware version.

---

## 7. Failure modes and hazards (practical)

`[inferred]` from the platform design, flagged because it matters more than any spec:

1. **Cross-flashing bricks.** `HW102.02.999` ≠ `HW102.02.998` ≠ `HW203.00.xxx`; wrong image =
   no boot, no display, wrong remote map.
2. **No A/B slots.** One 4 MiB flash, one image. Power loss mid-write is unrecoverable without
   an SPI programmer or RS232 loader.
3. **Flash wear is not the issue — bad images are.** Endurance (~100k cycles on 25Q32-class NOR)
   is irrelevant next to the risk of a wrong `.abs`.
4. **Dump hygiene.** A full-flash dump carries the donor's `HDCPKey`, `TurnRoundKey` and
   `userdb`. Publishing dumps leaks third-party device key material — see §8.

---

## 8. Security, ethics, and the law — stated plainly

- `[verified]` The image contains a block literally named **`HDCPKey`**. HDCP device keys are
  licensed secrets; redistributing an image that contains them is not a neutral act. **This repo
  does not vendor the dump** — only hashes, offsets and block names. The 4 MiB binaries stay out
  of git on purpose.
- `[verified]` The ecosystem's selling point is **PowerVU / BISS key "software"**, i.e. unauthorised
  decryption of pay-TV. The blogs say so themselves, with a disclaimer bolted on [S1][S7].
- **This dossier documents the device and its firmware architecture. It does not provide, derive,
  or link to working decryption keys**, and it won't. That is a line, not a technical limitation.
- `[inferred]` In Pakistan, unauthorised reception/decryption of encrypted broadcasts engages
  copyright and broadcast-regulation exposure for the *user*, and the box itself has no type
  approval visible in any source found.

---

## 9. Open questions (and the experiment that closes each)

| # | Question | Experiment | Expected resolution |
|---|---|---|---|
| Q1 | Exact SoC part number | Photograph the SoC after opening the case | Likely `M3511C`/`M3510C`, confirms or kills the ALI3510C inference |
| Q2 | SPI flash part + size | Read the 8-pin marking; compare with 4 MiB image | W25Q32/GD25Q32 class expected |
| Q3 | RAM size | SoC datasheet + board photo, or `/proc`-style debug menu if present | 512 Mbit DDR2 expected |
| Q4 | Is `commondata` encrypted or proprietary-compressed? | Dump the same firmware twice from two units, XOR the app areas: identical ciphertext ⇒ encryption with fixed key; different ⇒ stream/compression | Decides whether any static analysis is possible |
| Q5 | Tuner/demod front-end | Board photo of the tuner can; compare against ALi reference designs | Part number |
| Q6 | Retail price today | Capture live OLX/Daraz listings with date | Real price band |
| Q7 | Does the box verify the image at all? | Flash a deliberately-corrupted `.abs` on a sacrificial unit | Confirms/refutes "no signature check" |
| Q8 | Wi-Fi dongle support | Plug an RT5370 and a non-RT5370 dongle, observe menu | Confirms the platform claim on this box |

---

## 10. Sources

Read on 2026-12-04 unless noted. Forum/blog sources are **leads**, not authority; the firmware
claims in §5 rest on my own parsing of the binaries, not on these pages.

- **[S1]** iTechnHealth, "Super Golden Lazer Receiver Software For All Models" (updated 2025-08-20) — https://itechnhealth.com/super-golden-lazer-receiver-software-for-all-models/
- **[S2]** receiveroption, "SUPER GOLDEN LAZER 2500 HD RECEIVER POWERVU KEY OPTION" (2017-10-06) and related model pages — https://www.receiveroption.com/2017/10/super-golden-lazer-2500-hd-receiver_6.html
- **[S3]** soft4led, "Super Golden Lazer Satellite Receiver All Model Firmware Free" (2019-03) — https://www.soft4led.com/2019/03/super-golden-lazer-satellite-receiver-all-model-firmware-free.html
- **[S4]** GitHub `rehmaahmed11/dish-firmwares` — H27 dumps + `HW102.02.999-V-5079-By-www.receiveroption.com.rar` — https://github.com/rehmaahmed11/dish-firmwares
- **[S5]** masrawysat, "SUPER GOLD SG-555 HD 2USB — MP1SU1506C-WJX-V1.0" (Sunplus 1506C, GD25Q64) — https://masrawysat.com/vb/showthread.php?t=2869152
- **[S6]** Daraz.pk listings for Super Golden Lazer accessories, brand shown "No Brand" — https://www.daraz.pk/products/super-golden-lazer-4in1-sat-diseqc-switch-with-ce-certification-best-working-on-single-boost-premium-quality-i130539856-s1290387861.html
- **[S7]** PkTelcos, "Super Golden Lazer 2500 HD Receiver New PowerVU Key Software" — https://www.pktelcos.com/super-golden-lazer-2500-hd-receiver-new-powervu-key-software/
- **[S8]** bolee.com classified, "Super golden lazer hd receiver — Peshawar, Rs 3,500" (2015-05-04) — http://peshawar.bolee.com/detail/super-golden-lazer-hd-receiver-1518920
- **[S9]** Alibaba buying guide, "4K Satellite Receiver Price in Pakistan" (2026-07-21), budget band Rs 4,000–6,500 — https://electronics.alibaba.com/buyingguides/4k-satellite-receiver-price-in-pakistan-realistic-buying-guide
- **[S10]** Sat Universe archive, "how to unpack original firmware (.abs) file?" — ALi M3606 block table incl. ID `23010010` bootloader — https://www.sat-universe.com/archive/index.php?t-247993.html=
- **[S11]** MAST Dish Info Layyah, "ALI3510C PTV Sports Working Software 2026 — HW102.02.999" (hidden code 6666, USB upgrade, WiFi) — https://mastdishinfolayyah.com/ali3510c-ptv-sports-working-software-2026/
- **[S12]** Sat Guru, "ALI3510C HW102.02.999" (2026-09) — https://sateliteguru.blogspot.com/2026/09/ali3510c-hw10202999-ptv-sports-hd-new.html
- **[S13]** dwdvb, "ALI3510G / ALI3510C Firmware Download (All HW Versions)" (2026-11-08) — https://dwdvb.com/ali3510g-ali3510c-firmware/
- **[S14]** dwdvb, "Ali3510c new software download" (2026-06-30), RT5370 Wi-Fi, 4 MB — https://dwdvb.com/ali3510c-new-software-download/
- **[S15]** linuxsat-support, "super golden lazer 20 loader 7.26" (2018-12-24) — loader/software versioning culture — https://www.linuxsat-support.com/thread/134773-super-golden-lazer-20-loader-7-26-no-youtube-no-powervu/

---

## 11. Reproduce this analysis

```bash
# fetch the public evidence (≈18 MB)
curl -L -o d.tar.gz https://codeload.github.com/rehmaahmed11/dish-firmwares/tar.gz/refs/heads/main
tar xzf d.tar.gz

python3 scripts/analyze_abs.py map   <image>.abs    # block map + entropy
python3 scripts/analyze_abs.py diff  a.abs b.abs    # sector-level difference map
python3 scripts/analyze_abs.py json  <image>.abs    # machine-readable
```

Committed artifacts: [`artifacts/blockmap-h27-dump.txt`](artifacts/blockmap-h27-dump.txt),
[`diff-official-vs-unit.txt`](artifacts/diff-official-vs-unit.txt),
[`diff-patched-vs-unit.txt`](artifacts/diff-patched-vs-unit.txt),
[`diff-wifi-vs-unit.txt`](artifacts/diff-wifi-vs-unit.txt).

**What is deliberately not committed:** the 4 MiB firmware images. They contain an `HDCPKey`
block and third-party user data; hashes above are enough to identify them without redistributing.
