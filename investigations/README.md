# Investigations (`investigations/`)

Closed reverse-engineering and emulator execution-trace studies, kept intact with their
cryptographic manifests and reproduction scripts.

| Study | Target | Status | Entry point |
|---|---|---|---|
| [`alisimulator/`](alisimulator/README.md) | ALi M3510C / C3503C vendor dump & custom SDK under AliSimulator (Reports 1–5, 2026-12-05) | Closed (partial execution chain verified; no hardware access) | [`alisimulator/report5/FINAL_REPORT.md`](alisimulator/report5/FINAL_REPORT.md) |

## How this differs from `docs/research/`

- **`docs/research/`** holds concise, ongoing **device dossiers** (hardware identification,
  chip probes, memory maps, diffs).
- **`investigations/`** holds **self-contained evidence archives** (traces, CSV tables,
  screenshots, source excerpts, `SHA256SUMS.txt` manifests, and zipped prior reports).

Evidence labels follow [`AGENTS.md` §5](../AGENTS.md): `VERIFIED` means directly observed
in cited files/source/emulator runs (not physical silicon proof unless explicitly stated),
`INFERRED` means stated reasoning from observations, `UNKNOWN` means insufficient evidence,
and `NOT TESTED` means not attempted.
