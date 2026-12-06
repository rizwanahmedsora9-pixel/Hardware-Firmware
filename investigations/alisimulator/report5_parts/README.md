# Report 5 archive (split parts)

The final investigation archive is split into three ordered parts so that no
committed binary exceeds the repository's 5 MB per-blob limit (`AGENTS.md` Rule 4).
The parts are raw bytes of the original ZIP, not independent ZIPs. Reassemble from
the repository root with:

```sh
python3 investigations/alisimulator/report5_parts/restore.py
unzip -t investigations/alisimulator/report5.zip
```

By default, `restore.py` writes `investigations/alisimulator/report5.zip` (which is
gitignored so it cannot be accidentally committed as a 10 MB blob). Pass
`--output <path>` to write elsewhere.

The script validates the combined SHA-256 before creating the archive and will
not overwrite an existing file with different contents. The expected archive is
10,053,792 bytes with 109 entries and SHA-256
`35c055be8a0c87afb5e8c053e45fa59f2502ea30a1b4a7833384ce9502958d09`.

To browse the exact same archive without reassembling it, open
[`../report5/FINAL_REPORT.md`](../report5/FINAL_REPORT.md) (108/108 entries verified
by `../report5/analysis_output/final/SHA256SUMS.txt`, including unchanged copies of
Reports 1–4 under `../report5/analysis_output/previous_reports/`).
