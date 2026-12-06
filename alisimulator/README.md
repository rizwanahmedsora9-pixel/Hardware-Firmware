# AliSimulator sidecars (`alisimulator/`)

This folder holds every AliSimulator remote/profile sidecar (`.abs.json`) for our
custom ALi M3510C / C3503C firmware builds so **`MENU` and remote buttons always
work** without `no remote key table in sidecar/profile or RAM` errors.

Browse the live list of registered sidecars in **[`sidecars/INDEX.md`](sidecars/INDEX.md)**.

## Folder layout

```text
alisimulator/
├── README.md                        # This guide
└── sidecars/
    ├── INDEX.md                     # Auto-generated table of every sidecar added here
    ├── firmware_0001.abs.json       # Exact SHA-256 / SHA-1 sidecar for builds/0001/firmware_0001.abs
    ├── firmware_0002.abs.json       # Auto-added whenever a new firmware build is generated
    ├── firmware.abs.json            # Exact SHA-256 / SHA-1 sidecar for downloads/firmware.abs
    ├── ali_m3510c_fw.abs.json       # Reusable auto-match profile for build/ali_m3510c_fw.abs
    └── repacked.abs.json            # Reusable auto-match profile for images named repacked.abs
```

## How every new firmware build stays matched automatically

Whenever you run `make full`, `make alisim`, or `make abs` in `ali_m3510c_fw/`:

1. `tools/gen_alisim_sidecar.py` parses `ali_m3510c_fw/drivers/driver_ir.c` directly
   (single source of truth) and sets `device.irCoding = "nec"`, `simulator.irKeyTable`,
   and `simulator.irKeyNames` (34 VKEYs / 36 button names; standard NEC address `0x00`).
2. `tools/archive_build.py` saves the exact per-build sidecar beside each new image
   (`ali_m3510c_fw/builds/NNNN/firmware_NNNN.abs.json`).
3. `tools/sync_alisim_sidecars.py` automatically:
   - copies `firmware_NNNN.abs.json` into **`alisimulator/sidecars/`** (preserving older
     builds' sidecars untouched if scancodes ever change later),
   - refreshes the reusable `autoMatchFilename` profiles (`ali_m3510c_fw.abs.json` and
     `repacked.abs.json`, fail-closed to C3503C variant `0xC000`),
   - updates **[`sidecars/INDEX.md`](sidecars/INDEX.md)** (and lists any custom `.json`
     you drop in manually without deleting it),
   - syncs all sidecars and `.abs` build links into the bundled AliSimulator cache
     (`ali_m3510c_fw/build/.alisim/AliSimulator_Repacked_Remote_App/dumps/`), so every
     build and sidecar shows up inside **`tv_gui.py`'s `Dump:` and `JSON:` dropdowns**.

Because each `firmware_NNNN.abs.json` carries exact `image.sha256`, `image.sha1`, and
`image.size`, opening an archived `.abs` from **any folder — even after renaming it —**
automatically matches its sidecar once synced into `AliSimulator/dumps/`.

## Commands

```bash
# 1. Refresh alisimulator/sidecars/ + INDEX.md (and auto-extracted AliSimulator dumps/)
make -C ali_m3510c_fw alisim-sync

# 2. Sync into YOUR OWN local AliSimulator folder (Linux / macOS)
make -C ali_m3510c_fw alisim-sync ALISIM_DIR=/path/to/AliSimulator_Repacked_Remote_App

# 3. Same on Windows (copies .abs files into dumps/ instead of symlinking)
py ali_m3510c_fw/tools/sync_alisim_sidecars.py --alisim-dir C:\path\to\AliSimulator_Repacked_Remote_App --copy-builds

# 4. Launch AliSimulator TV GUI directly with all builds & sidecars loaded
make -C ali_m3510c_fw alisim-gui

# 5. List or verify every registered sidecar
make -C ali_m3510c_fw alisim-list
make -C ali_m3510c_fw builds-verify
```

### Adding your own custom sidecar

Drop any `.json` file into `alisimulator/sidecars/` and run `make -C ali_m3510c_fw alisim-sync`.
It is preserved automatically, shown in `sidecars/INDEX.md`, and copied into `dumps/`.

> **Hardware safety note:** These sidecars and firmware builds are for **AliSimulator /
> research only**. Do not flash repacked `.abs` images to a physical receiver without
> completing `ali_m3510c_fw/docs/BRINGUP.md` §3–§4.
