# AliSimulator (Ready-to-Run Standalone App + Latest Firmware + Sidecars)

This folder is the **complete, working AliSimulator application** pre-loaded
with:

1. **The full simulator app** (`src/`, optional fast C++ core in `cpp/`,
   `requirements.txt`, and one-click launchers for Windows, macOS, and Linux).
2. **All remote-control sidecars** (`dumps/*.abs.json`, mirrored from
   [`sidecars/`](sidecars/INDEX.md)), so `MENU` and remote keys work immediately
   with no `no remote key table` error.
3. **A real copy of the latest built 4 MiB `.abs` firmware** inside `dumps/`
   (recorded in `dumps/LATEST.txt`, updated automatically on every build — e.g.
   `firmware_0001.abs` → `firmware_0002.abs` → …). No symlinks are used, so
   downloading this folder alone works on Windows, macOS, and Linux.

> **Hardware safety notice:** The bundled `.abs` image is a **simulator /
> research build**. Do **not** flash it to a physical satellite receiver.

---

## Quick start (2 steps after downloading `alisimulator/`)

### Step 1 — Install Python dependencies (once)

Requires Python 3.10+ (with `tkinter` included in standard Windows/macOS Python
installers; on Debian/Ubuntu install `python3-tk` if missing).

```bash
cd alisimulator
pip install -r requirements.txt
```

### Step 2 — Launch (auto-loads the latest built firmware)

| Platform | TV + Remote GUI (recommended) | Step / Register Debugger GUI |
|---|---|---|
| **Windows** | Double-click **`run_tv.bat`** | Double-click **`run_debugger.bat`** |
| **macOS / Linux** | **`./run_tv.sh`** | **`./run_debugger.sh`** |
| **Any OS (CLI)** | **`python3 run_tv.py`** | **`python3 run_tv.py --debugger`** |

Running `python3 src/tv_gui.py` or `python3 src/gui_simulator.py` with **no
arguments** also auto-loads the latest firmware from `dumps/LATEST.txt`.

To open a different image explicitly:

```bash
python3 run_tv.py path/to/other_firmware.abs
python3 run_tv.py --print-default    # show which image will auto-load
```

---

## Folder layout

```text
alisimulator/
├── README.md                    # This file
├── UPSTREAM_README.md           # Original AliSimulator README from vendor ZIP
├── BUNDLE_INDEX.md              # Original bundle index from vendor ZIP
├── requirements.txt             # unicorn, numpy, pillow
├── run_tv.py                    # Cross-platform launcher (checks deps, auto-loads LATEST.txt)
├── run_tv.bat / run_tv.sh       # Double-click / shell launcher for TV + remote GUI
├── run_debugger.bat / .sh       # Double-click / shell launcher for debugger GUI
├── src/                         # AliSimulator Python application (tv_gui.py, simulator.py, chips/…)
├── cpp/                         # Optional fast C++ emulator source (see cpp/build.sh, cpp/build.bat)
├── dumps/                       # Auto-loaded firmware + live sidecars (used by tv_gui.py)
│   ├── LATEST.txt               # Filename auto-loaded on startup (e.g. firmware_0001.abs)
│   ├── firmware_0001.abs        # Real 4 MiB copy of the LATEST compiled build (updates each build)
│   ├── firmware_0001.abs.json   # Exact SHA-256 sidecar for build 0001 (all old sidecars kept)
│   ├── firmware.abs.json        # Exact SHA-256 sidecar for downloads/firmware.abs
│   ├── ali_m3510c_fw.abs.json   # Auto-match profile for any C3503C build named ali_m3510c_fw.abs
│   └── repacked.abs.json        # Auto-match profile for any C3503C build named repacked.abs
└── sidecars/                    # Tracked sidecar registry + INDEX.md table
    ├── INDEX.md                 # Auto-generated list of every sidecar & active firmware
    └── *.abs.json
```

> **Note on earlier firmware builds:** `dumps/` holds **only the single latest**
> 4 MiB `.abs` copy so `alisimulator/` stays small (~5.7 MiB), while **all**
> historical `firmware_NNNN.abs` builds remain permanently archived in
> `../ali_m3510c_fw/builds/0001/`, `0002/`, … and **all** their `.abs.json`
> sidecars stay in `dumps/` so opening any older build still matches its remote
> key table by SHA-256 automatically.

---

## Automatic updates when you compile new firmware

From the repository root, every build automatically refreshes `alisimulator/`:

```bash
make -C ali_m3510c_fw full          # 6-gate pipeline + archive builds/NNNN/ + update alisimulator/
make -C ali_m3510c_fw alisim        # fast C-edit loop + archive + update alisimulator/
make -C ali_m3510c_fw abs           # compile + repack + archive + update alisimulator/
make -C ali_m3510c_fw alisim-sync   # manually re-sync sidecars/ and latest .abs into dumps/
make -C ali_m3510c_fw alisim-list   # print active auto-loaded firmware & all registered sidecars
make -C ali_m3510c_fw alisim-gui    # sync and launch run_tv.py
```

* When a custom/user `.json` or `.abs` file is placed in `dumps/` (or
  `sidecars/`), `sync_alisim_sidecars.py` preserves it (it only updates/retires
  filenames listed in `dumps/.managed_sidecars.json`).
* Inside `tv_gui.py`, keep **`JSON: Auto`** and **`IR: Auto`**. All sidecars
  in `dumps/` (including standalone profiles `ali_m3510c_fw.abs.json` and
  `repacked.abs.json`) are also selectable directly from the **`JSON:`**
  dropdown. Remote keys clicked during boot are held until the sidecar's
  firmware-ready marker is seen, rather than being silently consumed too early.
  The custom PAL 720x576 profile stretches every captured frame—boot, live
  display, menus, dialogs and saved screenshots—to fill the 1280x720 preview,
  not just the Main Menu. This intentionally maps the 4:3 raster to 16:9; set
  `simulator.previewStretch` to `false` to preserve aspect with side bars.

---

## Upstream provenance & patches (`src/`)

Extracted from `vendor/AliSimulator_Repacked_Remote_App_Source.zip` (omitting
1,755 historical regression files under upstream `tests/`; the vendor ZIP itself
is kept untouched). Only **4 source files** are patched in `src/`:

1. **`src/dump_catalog.py`**
   - Skip dotfiles (such as `.managed_sidecars.json`) when walking `dumps/`.
   - Added `default_dump(fallback)` resolving `dumps/LATEST.txt` → highest
     `firmware_NNNN.abs` → `ali_m3510c_fw.abs` / `repacked.abs` / `firmware.abs`
     → first image in `dumps/` → `fallback`.
   - Extended `sidecar_presets()` to include standalone `*.json` sidecars in
     `dumps/` so auto-match and historical profiles appear in the `JSON:` dropdown.
2. **`src/tv_gui.py`**
   - Added Caps Lock (`keysym.lower()`) fallback in `on_key()` so keyboard
     shortcuts keep working with Caps Lock enabled, and mapped Tk's dedicated
     `Menu` keysym to the MENU action.
   - Queues remote input until the matching sidecar's firmware-ready marker
     appears, so a click during the boot screen is not consumed before the IR
     driver is initialized.
   - Changed default no-arg image in `main()` from `"dump_maciej.bin"` to
     `dump_catalog.default_dump("dump_maciej.bin")`.
3. **`src/gui_simulator.py`** (CRLF line endings preserved)
   - Changed default no-arg image in `main()` from `"dump.bin"` to
     `dump_catalog.default_dump("dump.bin")`.
4. **`src/gma_capture.py`**
   - Added `fit_to_canvas()` to scale a sidecar-declared native display raster
     into the TV preview, either preserving display aspect or stretching across
     the entire canvas when the profile requests it.

Optional C++ speedup backend sources are in `cpp/` — see [`UPSTREAM_README.md`](UPSTREAM_README.md).
