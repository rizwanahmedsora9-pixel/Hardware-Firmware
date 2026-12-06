# Vendor reference inputs (`vendor/`)

Read-only third-party reference files supplied for firmware packaging, static analysis,
and AliSimulator emulation. **Treat every file here as immutable** — never overwrite or
patch files inside `vendor/` in place.

These are **not** custom firmware builds produced by `ali_m3510c_fw/`. For custom
firmware binaries, see [`../ali_m3510c_fw/dist/`](../ali_m3510c_fw/dist/README.txt) and
[`../ali_m3510c_fw/downloads/`](../ali_m3510c_fw/downloads/README.md).

## Inventory

`[verified]` Sizes and SHA-256 digests match [`../investigations/alisimulator/report5/analysis_output/final/INPUT_HASHES.txt`](../investigations/alisimulator/report5/analysis_output/final/INPUT_HASHES.txt):

| File | Description | Size (bytes) | SHA-256 |
|---|---|---:|---|
| `dump202611220912.abs` | Supplied 4 MiB ALi NCRC chunked vendor flash dump (`C3503`, variant `0xC000`, 13 linked records) | `4,194,304` (4.00 MiB) | `469a1f0be5600b3bd69962105c54774256607d3cd6268993ccbb1812e39b00f6` |
| `AliSimulator_Repacked_Remote_App_Source.zip` | Bundled AliSimulator emulator source archive (1,878 ZIP entries) | `5,869,562` (5.60 MiB) | `ba388543921c849a133d15bc42f766eb26ec0bb7ac3654fe22687299fad02f21` |

> **Blob-size policy note (`AGENTS.md` Rule 4):** `AliSimulator_Repacked_Remote_App_Source.zip`
> is 5.60 MiB (5,869,562 bytes), slightly above the repository's 5 MB binary-blob guideline.
> It was committed in earlier history prior to repository reorganization and moved here with
> `git mv` (identical Git blob SHA; no new oversized blob introduced).

## Verify integrity

```bash
sha256sum vendor/dump202611220912.abs vendor/AliSimulator_Repacked_Remote_App_Source.zip
```

## Usage with the firmware pipeline

`ali_m3510c_fw/Makefile` (`ABS_DUMP`) and `ali_m3510c_fw/tools/full_pipeline.sh` (`DUMP`)
default to `vendor/dump202611220912.abs`, and `tools/resolve_alisim.sh` automatically
extracts `vendor/AliSimulator_Repacked_Remote_App_Source.zip` into the gitignored cache
`ali_m3510c_fw/build/.alisim/` when `ALISIM_SRC` is unset:

```bash
# Install pipeline Python dependencies once
pip install -r ali_m3510c_fw/requirements-pipeline.txt

# Run the full 6-gate firmware pipeline (auto-unpacks AliSimulator)
make -C ali_m3510c_fw full

# Or point explicitly to an external checkout/extraction
ALISIM_SRC=/tmp/ali-sim/AliSimulator_Repacked_Remote_App/src make -C ali_m3510c_fw full
```

To inspect the vendor dump's NCRC structure without modifying it:

```bash
python3 scripts/analyze_abs.py map vendor/dump202611220912.abs
```
