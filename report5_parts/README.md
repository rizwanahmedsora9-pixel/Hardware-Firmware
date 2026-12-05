# Report 5 archive

The final investigation archive is split into three ordered parts so that no
committed binary exceeds the repository's 5 MB per-blob limit. The parts are
bytes of the original ZIP, not independent ZIPs. Reassemble from the repository
root with:

```sh
python3 report5_parts/restore.py
unzip -t report5.zip
```

The script validates the combined SHA-256 before creating the archive and will
not overwrite an existing file with different contents. The expected archive is
10,053,792 bytes with 109 entries and SHA-256
`35c055be8a0c87afb5e8c053e45fa59f2502ea30a1b4a7833384ce9502958d09`.
This is the unchanged final report, including Reports 1–4; `analysis_output/final/`
contains its final audit working files separately. The raw archive is not stored
as one Git blob because it exceeds the repository limit.
