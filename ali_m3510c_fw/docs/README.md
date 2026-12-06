# Firmware documentation (`ali_m3510c_fw/docs/`)

Documentation for the custom freestanding C99 MIPS32r2 firmware targeting the
**ALi M3510C / C3503C** DVB-S2 satellite receiver.

## Core architecture & bring-up guides

| Document | Purpose |
|---|---|
| [`MASTER_IMPLEMENTATION_PLAN.md`](MASTER_IMPLEMENTATION_PLAN.md) | Target profile (M3510C only), full evidence ledger, feature completeness matrix, phased bring-up & acceptance plan |
| [`BRINGUP.md`](BRINGUP.md) | **Read before flashing.** Honest ledger of verified vs assumed hardware register addresses, flash partition mismatch, bench checklist, recovery |
| [`BUILD.md`](BUILD.md) | LLVM cross-build (`clang` → `ld.lld` → `llvm-objcopy`), exact commands, memory layout, and toolchain defects exposed |
| [`C3503C-VALIDATED-MAPPING.md`](C3503C-VALIDATED-MAPPING.md) | Summary of validated C3503C/M3510C mappings plus separate record of the user's real-board report |
| [`SIMULATOR.md`](SIMULATOR.md) | How to run the in-repo JavaScript MIPS32 simulator (`sim/`), what it proves, and what it does **not** prove |
| [`UPGRADE-FILE.md`](UPGRADE-FILE.md) | Container guide: raw `ali_m3510c_fw.bin` vs `ALIFW01` `FIRMWARE.BIN` vs 4 MiB `.abs`, and why loaders reject raw payloads |

## Verification reports & captures

- **[`verification/`](verification/README.md)** — Dated point-in-time test and emulator verification reports (`2026-12-05`).
- **[`images/`](images/)** — All rendered OSD previews (`osd-menu.png`, `osd-banner.png` from `make preview`), in-repo JS simulator frames (`sim-*.png`), and AliSimulator GMA captures (`alisim-*.png`, `firmware-menu-alisimulator.png`).

## Related repository documentation

- Closed AliSimulator vendor dump & custom SDK trace audit (Reports 1–5):
  [`../../investigations/alisimulator/README.md`](../../investigations/alisimulator/README.md)
- Super Golden Lazer H27 device dossier & SoC map:
  [`../../docs/research/super-golden-lazer-h27/dossier.md`](../../docs/research/super-golden-lazer-h27/dossier.md)
