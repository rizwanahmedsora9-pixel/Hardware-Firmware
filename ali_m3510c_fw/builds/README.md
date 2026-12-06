# Numbered 4 MiB firmware builds (`builds/`)

Every time the C code is compiled and packed into a 4 MiB ALi NCRC `.abs` image
(`make full`, `make alisim`, or `make abs`), `tools/archive_build.py` saves a
copy here in its own sequential folder (`0001/`, `0002/`, `0003/`, …) — outside
the scratch `build/` directory, so `make clean` never deletes saved builds.

> **Hardware safety notice:** Every `firmware_NNNN.abs` here is a **simulator /
> research build** (`4,194,304` bytes, repacked from `vendor/dump202611220912.abs`).
> **Do not flash** to a physical receiver until `../docs/BRINGUP.md` §3–§4 are
> reconciled for your exact board. (Flat `full_4mb_flash.bin` images with erased
> bootloaders are intentionally excluded and rejected by `archive_build.py`.)

## Layout per build

```text
builds/
├── README.md                  # This file
├── INDEX.md                   # Auto-generated summary table of every build
├── 0001/
│   ├── firmware_0001.abs      # 4 MiB ALi NCRC image (boots natively in AliSimulator)
│   ├── firmware_0001.abs.json # AliSimulator sidecar (device.irCoding="nec" + remote key map)
│   ├── firmware_0001.abs.sha256
│   ├── manifest.json          # Git rev, timestamp, label, payload/CRC/dump hashes, AliSimulator summary
│   ├── alisim-report.json     # Attached automatically after Gate 6 / `make alisim`
│   ├── alisim-uart.log        # Captured UART log (attached even if a test fails)
│   └── screens/               # AliSimulator TV display captures (abs-*-display.png)
└── 0002/
    └── ...
```

> **Using remote buttons in AliSimulator (`tv_gui.py`):** every build's
> `firmware_NNNN.abs.json` is stored both beside the image here **and** in the
> central sidecar folder [`../../alisimulator/sidecars/`](../../alisimulator/sidecars/INDEX.md)
> (automatically synced into AliSimulator's `dumps/` folder via `make alisim-sync`,
> together with reusable `ali_m3510c_fw.abs.json` and `repacked.abs.json` profiles).
> Keep `JSON: Auto` and `IR: Auto` in `tv_gui.py` so `MENU` and remote keys work
> even if you move or rename a `.abs` file.

## Useful commands

```bash
# Run full 6-gate pipeline and archive the next numbered build (with optional label)
make -C ali_m3510c_fw full LABEL="menu-color-tweak"

# Fast C-edit loop: rebuild -> pack next numbered 4 MiB .abs -> test in AliSimulator
make -C ali_m3510c_fw alisim LABEL="try-new-banner"

# Pack a numbered 4 MiB .abs without running AliSimulator
make -C ali_m3510c_fw abs LABEL="wip"

# Skip saving to builds/ for throwaway checks
make -C ali_m3510c_fw alisim ARCHIVE=0
./ali_m3510c_fw/tools/full_pipeline.sh --no-archive

# Verify every archived build's size, NCRC magic, and SHA-256 checksum
make -C ali_m3510c_fw builds-verify
```

See [`INDEX.md`](INDEX.md) for the live list of builds.
