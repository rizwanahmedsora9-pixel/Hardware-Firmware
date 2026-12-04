# Research index

One directory per device/platform. Each dossier follows the same shape: identification card with
confidence tags, evidence base, hardware platform, firmware anatomy, ecosystem, hazards, open
questions with the experiment that closes each, and dated sources. Claims are tagged
`[verified]` / `[inferred]` / `[speculative]` per [AGENTS.md §5](../../AGENTS.md).

| Study | Subject | Status | Verdict |
|---|---|---|---|
| [`super-golden-lazer-h27/`](super-golden-lazer-h27/dossier.md) | Super Golden Lazer H27 satellite receiver | first pass, 2026-12-04 | ALi3510C-class rebadged FTA box; platform identified from firmware, exact SoC still needs a case photo |

**Rule for every study:** binaries are analysed, hashed and described — but not redistributed when
they contain licensed key material (HDCP/DRM) or third-party user data. Keep the evidence
reproducible (`scripts/analyze_abs.py`) and the dumps out of git.
