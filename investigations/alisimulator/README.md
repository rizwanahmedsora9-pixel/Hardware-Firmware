# AliSimulator investigation — ALi M3510C / C3503C (Reports 1–5)

Closed engineering audit (2026-12-05) consolidating **Reports 1 through 5** of the
supplied 4 MiB vendor dump (`vendor/dump202611220912.abs`) and separate custom SDK
firmware checks inside AliSimulator (`vendor/AliSimulator_Repacked_Remote_App_Source.zip`).

> **Do not edit files inside `report5/`.** Every file under `report5/` is pinned by
> `report5/analysis_output/final/SHA256SUMS.txt` (108/108 entries verified).

## Layout

```text
investigations/alisimulator/
├── README.md                  # This guide (reading order, errata, dedup audit, reproduction)
├── report5/                   # Complete extracted final bundle (single source of truth)
│   ├── FINAL_REPORT.md        # Start here — 25-section executive report
│   ├── README.md              # Original archive root note
│   ├── .gitattributes         # Preserves exact file bytes for SHA-256 checks (* -text)
│   └── analysis_output/
│       ├── final/             # 70 final tables, markdown analyses, probe scripts, logs, PNGs, source_refs/
│       ├── evidence/          # Selected Phase 3 and Phase 4 evidence extracts
│       └── previous_reports/  # Complete, byte-identical report1.zip .. report4.zip
└── report5_parts/             # Split chunks (< 5 MB each) + restore.py to rebuild report5.zip
```

## Recommended reading order

1. **Executive report:** [`report5/FINAL_REPORT.md`](report5/FINAL_REPORT.md)
2. **Architecture & flow:**
   - [`FINAL_M3510C_EXECUTION_ARCHITECTURE.md`](report5/analysis_output/final/FINAL_M3510C_EXECUTION_ARCHITECTURE.md)
   - [`FINAL_EXECUTION_FLOW.mmd`](report5/analysis_output/final/FINAL_EXECUTION_FLOW.mmd)
   - [`source_architecture_map.md`](report5/analysis_output/final/source_architecture_map.md)
3. **Summary status & maps:**
   - [`FINAL_COMPONENT_STATUS.csv`](report5/analysis_output/final/FINAL_COMPONENT_STATUS.csv)
   - [`FINAL_MEMORY_MAP.csv`](report5/analysis_output/final/FINAL_MEMORY_MAP.csv)
   - [`abs_record_map.csv`](report5/analysis_output/final/abs_record_map.csv) *(corrected 13-record map)*
   - [`lzma_handover_final.csv`](report5/analysis_output/final/lzma_handover_final.csv)
4. **Custom SDK verification audit:**
   - [`custom_sdk_final_audit.md`](report5/analysis_output/final/custom_sdk_final_audit.md)
   - [`custom_sdk_test_matrix.csv`](report5/analysis_output/final/custom_sdk_test_matrix.csv)
5. **Limits & open items:**
   - [`KNOWN_UNKNOWNS.md`](report5/analysis_output/final/KNOWN_UNKNOWNS.md)
6. **File inventory & checksums:**
   - [`ARTIFACT_INVENTORY.csv`](report5/analysis_output/final/ARTIFACT_INVENTORY.csv)
   - [`SHA256SUMS.txt`](report5/analysis_output/final/SHA256SUMS.txt)

## Earlier report archives (preserved verbatim inside `report5/`)

`[verified]` Each archive lives unchanged under `report5/analysis_output/previous_reports/`
and passes `unzip -t`:

| Archive | Phase / Content | Size (bytes) | SHA-256 |
|---|---|---:|---|
| `report1.zip` | Initial 30M-insn bounded trace (see Phase 1 errata below) + `maincode_host.bin` | `3,978,874` | `3c10d1e3b2661fcaaa54cf10b6b35f640446e6e73b354b2dc05b6afe59d1d857` |
| `report2.zip` | Corrected ABS record map, default/strict CRC vendor runs, pipeline evidence | `267,826` | `41bf90df995c024cf6211c84e598f09dd719c70eb63f19a9c1d820dc75b95ade` |
| `report3.zip` | Phase 3: 100k-callback startup traces, all 3 LZMA streams, display/MMIO logs | `1,775,480` | `ed426d09d92a2a0f170bf9759af4980faecbfeb1c75aba2f3e1c55badb50dc41` |
| `report4.zip` | Phase 4: zero-fill exit (1,041,368 pre-store callbacks), custom SDK 7/7 pipeline | `2,920,626` | `ec4aad50dc4ab909ec91c97293cc598bded1e984d93886467c0d1e075c7bf752` |

## Historical errata preserved from Report 1 working copy

During repository deduplication (2026-12-06), two short notes that had been added to the
unpacked Phase 1 working copies of `M3510C_AliSimulator_Complete_Execution_Trace.md` and
`README_REPRODUCE.md` (and therefore differed from the sealed copies inside `report1.zip`)
are preserved verbatim below:

1. **Chunk-length correction (`M3510C_AliSimulator_Complete_Execution_Trace.md`):**
   > **Correction:** This is the historical report. Its chunk lengths and maincode input
   > range are overstated; see `report2.zip` and
   > `ali_m3510c_fw/docs/verification/TRACE-AND-LINKER-UPDATE-2026-12-05.md` for the
   > corrected map and later execution/display evidence.
   *(Corrected record end is `offset + 16 + length`, giving maincode `[0x22080, 0x2bc381)`
   instead of Report 1's `[0x22080, 0x2bc3f1)`.)*

2. **Host-extracted binary note (`README_REPRODUCE.md`):**
   > The extracted `maincode_host.bin` is preserved in `report1.zip` rather than as a
   > standalone tracked file (repository policy excludes binary blobs over 5 MB). Running
   > the harness regenerates it locally.

## Verify integrity or reassemble `report5.zip`

```bash
# Verify every file inside the extracted report5/ bundle (108 files)
(cd investigations/alisimulator/report5 && sha256sum -c analysis_output/final/SHA256SUMS.txt)

# Verify the 4 embedded historical ZIPs
for n in 1 2 3 4; do
  unzip -tq "investigations/alisimulator/report5/analysis_output/previous_reports/report${n}.zip"
done

# Reassemble the exact 10,053,792-byte report5.zip locally (gitignored)
python3 investigations/alisimulator/report5_parts/restore.py
unzip -tq investigations/alisimulator/report5.zip
```

## Path note for re-running archived probe scripts

The frozen scripts inside `report5/analysis_output/final/` (e.g. `boot_copy_audit.py`,
`build_evidence.py`, `post_zero_probe.py`, `framebuffer_probe.py`) were left unmodified to
preserve their SHA-256 checksums. They assume repository-root paths from 2026-12-05:

- `dump202611220912.abs` → now at `vendor/dump202611220912.abs`
- `AliSimulator_Repacked_Remote_App_Source.zip` → now at `vendor/AliSimulator_Repacked_Remote_App_Source.zip`
- `report1.zip`..`report4.zip` → now at `investigations/alisimulator/report5/analysis_output/previous_reports/`
- `analysis_output/` → now at `investigations/alisimulator/report5/analysis_output/`

To replay commands from [`FINAL_REPRODUCTION_GUIDE.md`](report5/analysis_output/final/FINAL_REPRODUCTION_GUIDE.md)
verbatim, run in a temporary directory with symlinks to those paths rather than altering `report5/`.

## Deduplication audit (2026-12-06)

`[verified]` Prior to reorganization, the repository held duplicate copies totaling **~69.4 MiB**
at the root level. Every removed file was checked by SHA-256 against `report5/`:

| Removed duplicate path | Size removed | Byte-identical canonical location retained |
|---|---:|---|
| `report1.zip`..`report4.zip` (4 files at root) | 8.53 MiB | `report5/analysis_output/previous_reports/report{1..4}.zip` |
| `analysis_output/final/` (70 files + `.gitattributes`) | 10.27 MiB | `report5/analysis_output/final/` (covered by `report5/.gitattributes`) |
| `analysis_output/phase3/` (69 files) | 32.30 MiB | Inside `report5/analysis_output/previous_reports/report3.zip` |
| `analysis_output/phase4/` (47 files) | 18.26 MiB | Inside `report5/analysis_output/previous_reports/report4.zip` |
| `analysis_output/*` root files (15 files) | 0.08 MiB | Inside `report5/analysis_output/previous_reports/report1.zip` (2 errata notes preserved above) |
