# CRC comparison

**VERIFIED:** Default rewrites the emulated maincode CRC field to `4e435243`; strict preserves `5bcd77fe`. Original dump is unchanged. The two 100,000-row startup windows match in PC, raw bytes, ISA, decoded instruction and captured registers when absolute count is excluded (`startup_comparison.json`). All three decoder output hashes agree across modes in the device-observer runs (`lzma_operations.csv`).

**VERIFIED:** At the 100 million estimated-instruction checkpoint, default baseline ended at `0x801c2958` with `deadline`; strict baseline ended at `0x801c2588` with `idle`. The device-observer runs ended at `0x801c2588`/`idle` (default) and `0x8006450c`/`deadline` (strict). Report 2 saw the opposite default/strict pair from these baselines. First sampled nonblack display was 85M/95M in baselines and 90M/90M with observers (default/strict), with possible subsequent black samples.

**INFERRED:** Variability is consistent with fast-mode time-based instruction estimates, device/scheduler timing, instrumentation and sampling; the reversal means the old final-PC difference cannot be attributed confidently to CRC. It does not prove that CRC never alters control flow. A controlled exact-mode trace of the CRC decision, repeated trials, identical virtual-time endpoints and application state comparison are needed.
