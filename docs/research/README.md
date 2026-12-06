# Research index

One directory per device/platform. Each dossier follows the same shape: identification card with
confidence tags, evidence base, hardware platform, firmware anatomy, ecosystem, hazards, open
questions with the experiment that closes each, and dated sources. Claims are tagged
`[verified]` / `[inferred]` / `[speculative]` per [AGENTS.md §5](../../AGENTS.md).

| Study | Subject | Status | Verdict |
|---|---|---|---|
| [`super-golden-lazer-h27/`](super-golden-lazer-h27/dossier.md) · [SoC & memory map](super-golden-lazer-h27/soc-and-memory-map.md) | Super Golden Lazer H27 satellite receiver | second pass, 2026-12-04 | ALi MIPS32 SoC; bootloader probes chip IDs 0x3505/0x3503/0x3603/0x3701/0x3821 — die read from `0xB8000000>>16` on hardware |

**Rule for every study:** binaries are analysed, hashed and described — but not redistributed when
they contain licensed key material (HDCP/DRM) or third-party user data. Keep the evidence
reproducible (`scripts/analyze_abs.py`) and the dumps out of git.

For the closed AliSimulator C3503C/M3510C execution-trace investigation (Reports 1–5), see
[`investigations/alisimulator/`](../../investigations/alisimulator/README.md).
