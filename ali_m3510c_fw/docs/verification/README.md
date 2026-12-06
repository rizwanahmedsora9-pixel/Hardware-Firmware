# Firmware verification reports (`ali_m3510c_fw/docs/verification/`)

Dated point-in-time verification runs recorded during bring-up and emulator testing
on `2026-12-05`. Each report states what it tested, exact commands, and what it does
**not** prove (none of these runs touched physical receiver silicon).

| Report | Scope | Environment |
|---|---|---|
| [`VERIFICATION-2026-12-05.md`](VERIFICATION-2026-12-05.md) | Host checks/tests, LLVM build, static ELF verification, packaging, ASan/UBSan | Host GCC + LLVM |
| [`VERIFICATION-ALISIMULATOR.md`](VERIFICATION-ALISIMULATOR.md) | First boot of flat maincode payload in AliSimulator (UART 16550 byte LSR & M6303 IR fixes) | AliSimulator (`C3503` model, flat payload harness) |
| [`REAL-DUMP-CHECK-2026-12-05.md`](REAL-DUMP-CHECK-2026-12-05.md) | Cross-check of `vendor/dump202611220912.abs`, NCRC refusal guard in `pack_fw.py`, packed `.abs` native boot & GMA capture | AliSimulator (`C3503` variant `0xC000`, native NCRC boot) |
| [`VERIFICATION-PIPELINE-2026-12-05.md`](VERIFICATION-PIPELINE-2026-12-05.md) | Historical pipeline run, 6/6 NEC keys, GMA captures, sidecar probes | Clean build + AliSimulator (strict CRC) |
| [`TRACE-AND-LINKER-UPDATE-2026-12-05.md`](TRACE-AND-LINKER-UPDATE-2026-12-05.md) | Explicit `o32` ABI flags, linker stack/entry/DMA guards, and Report 1 chunk-length erratum (`offset + 16 + length`) | `zig cc` + negative linker guard tests + Report 2 |

All screenshots referenced by these reports live in [`../images/`](../images/).

For the later consolidated audit (Reports 1–5, including Phase 4's 11-suite run with
`flash_bounds`), see [`../../../investigations/alisimulator/report5/FINAL_REPORT.md`](../../../investigations/alisimulator/report5/FINAL_REPORT.md).
