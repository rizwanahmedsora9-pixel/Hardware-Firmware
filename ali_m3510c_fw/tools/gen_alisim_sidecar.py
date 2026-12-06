#!/usr/bin/env python3
"""Generate and verify AliSimulator `<image>.abs.json` sidecar profiles.

AliSimulator's TV GUI (`tv_gui.py`) and `AliMipsSimulator.press_key()` need two
facts from an image's adjacent `<image>.abs.json` sidecar (or SHA-256/SHA-1
match in `dumps/`) for this custom C3503C firmware:

  1. `device.irCoding = "nec"` — without an explicit sidecar value,
     `simulator.py` defaults C3503 (`chip_id == 0x3503`) images to extended NEC
     (`"ext00"`, `addr_hi == addr`), which `drivers/driver_ir.c` rejects because
     standard NEC requires `addr_hi == ~addr`.
  2. `simulator.irKeyTable` and `simulator.irKeyNames` — this freestanding C99
     firmware stores its key table in `k_spec_map[]` / `k_unverified_map[]`
     rather than vendor ALi Libcore's 8-byte `struct ir_key_map_t` layout, so
     `ir_remote.find_key_table(ram)` cannot discover keys automatically.
  3. `simulator.remoteReadyText` — the TV GUI holds remote input until the
     firmware prints its init-complete marker, so startup clicks are not lost.
  4. `simulator.nativeResolution`, `displayAspect` and `previewStretch` — the TV GUI
     stretches every PAL screen across the full preview by default; profiles can
     disable it to retain a centred 4:3 picture with side bars.

Scancodes are parsed directly from `drivers/driver_ir.c` (single source of
truth) and converted to AliSimulator's 16-bit table code (`ir16`) for standard
NEC address `0x00` (`addr_hi = 0xFF`):

    hi = bitrev8(~addr & 0xFF)   # 0xFF for addr = 0x00
    lo = bitrev8(~cmd  & 0xFF)
    ir16 = (hi << 8) | lo

which inverts `ir_remote.ir16_to_nec(ir16)` -> `(0x00, cmd)`.

Usage:
    python3 tools/gen_alisim_sidecar.py --abs build/ali_m3510c_fw.abs
    python3 tools/gen_alisim_sidecar.py --verify --abs builds/0001/firmware_0001.abs
    python3 tools/gen_alisim_sidecar.py --selftest
"""
from __future__ import annotations

import argparse
import datetime as dt
import hashlib
import json
import os
import re
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
FW_ROOT = HERE.parent
DEFAULT_DRIVER_IR = FW_ROOT / "drivers" / "driver_ir.c"
DEFAULT_MAIN_C = FW_ROOT / "main.c"
DEFAULT_NEC_ADDR = 0x00

BITREV8 = bytes(int(f"{i:08b}"[::-1], 2) for i in range(256))

# Firmware KEY_* -> (AliSimulator ir_remote.VKEYS number, symbolic button names).
# Only buttons genuinely defined by drivers/driver_ir.c are emitted; unmapped
# GUI buttons (TVRADIO, RECALL, PAGE+, PAGE-, SUBTITLE) are deliberately omitted
# so AliSimulator never silently aliases an unrelated key.
KEY_TO_VKEY_AND_NAMES: dict[str, tuple[int, tuple[str, ...]]] = {
    "KEY_0":        (0,  ("0",)),
    "KEY_1":        (1,  ("1",)),
    "KEY_2":        (2,  ("2",)),
    "KEY_3":        (3,  ("3",)),
    "KEY_4":        (4,  ("4",)),
    "KEY_5":        (5,  ("5",)),
    "KEY_6":        (6,  ("6",)),
    "KEY_7":        (7,  ("7",)),
    "KEY_8":        (8,  ("8",)),
    "KEY_9":        (9,  ("9",)),
    "KEY_LEFT":     (10, ("LEFT",)),
    "KEY_RIGHT":    (11, ("RIGHT",)),
    "KEY_UP":       (12, ("UP",)),
    "KEY_DOWN":     (13, ("DOWN",)),
    "KEY_OK":       (14, ("OK", "ENTER")),
    "KEY_MENU":     (15, ("MENU",)),
    "KEY_EXIT":     (16, ("EXIT", "BACK")),
    "KEY_POWER":    (17, ("POWER",)),
    "KEY_MUTE":     (18, ("MUTE",)),
    "KEY_AUDIO":    (22, ("AUDIO",)),
    "KEY_INFO":     (27, ("INFO",)),
    "KEY_CH_UP":    (32, ("CH+",)),
    "KEY_CH_DOWN":  (33, ("CH-",)),
    "KEY_VOL_UP":   (34, ("VOL+",)),
    "KEY_VOL_DOWN": (35, ("VOL-",)),
    "KEY_EPG":      (40, ("EPG",)),
    "KEY_TTX":      (41, ("TEXT",)),
    "KEY_FAV":      (43, ("FAV",)),
    "KEY_SAT":      (44, ("SAT",)),
    "KEY_LIST":     (49, ("LIST",)),
    "KEY_RED":      (51, ("RED",)),
    "KEY_GREEN":    (52, ("GREEN",)),
    "KEY_YELLOW":   (53, ("YELLOW",)),
    "KEY_BLUE":     (54, ("BLUE",)),
}

# Mirrors AliSimulator src/dump_catalog.py SCHEMA so offline verification works
# even before the vendor ZIP is extracted.
SCHEMA: dict[str, list[str] | None] = {
    "file": None,
    "device": [
        "brand", "model", "type", "board", "soc", "family",
        "demod", "tuner", "flash", "panel", "irCoding",
    ],
    "image": ["kind", "version", "date", "size", "sha1", "layout"],
    "source": ["url", "site", "author", "date", "login", "note"],
    "simulator": [
        "boots", "application", "display", "panelText",
        "nativeResolution", "displayAspect", "previewStretch", "remoteReadyText", "note",
    ],
    "desc": None,
}

_ARRAY_RE_TMPL = r"static\s+const\s+ir_map_t\s+{name}\s*\[\s*\]\s*=\s*\{{(.*?)\}}\s*;"
_ENTRY_RE = re.compile(r"\{\s*(0x[0-9A-Fa-f]+|\d+)\s*,\s*(KEY_[A-Z0-9_]+)\s*\}")
_VERSION_RE = re.compile(r'#\s*define\s+FW_VERSION\s+"([^"]+)"')


class SidecarError(Exception):
    """Raised when parsing driver_ir.c or validating an image fails."""


def nec_to_ir16(address: int, command: int) -> int:
    """Encode standard NEC (address, command) as AliSimulator 16-bit table code."""
    if not (0 <= address <= 0xFF and 0 <= command <= 0xFF):
        raise SidecarError(f"NEC byte out of range: addr={address!r} cmd={command!r}")
    hi = BITREV8[(~address) & 0xFF]
    lo = BITREV8[(~command) & 0xFF]
    return (hi << 8) | lo


def ir16_to_nec(ir16: int) -> tuple[int, int]:
    """Decode AliSimulator 16-bit table code to standard NEC (address, command)."""
    if not (0 <= ir16 <= 0xFFFF):
        raise SidecarError(f"ir16 out of range: {ir16!r}")
    return (~BITREV8[(ir16 >> 8) & 0xFF]) & 0xFF, (~BITREV8[ir16 & 0xFF]) & 0xFF


def _strip_c_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    text = re.sub(r"//[^\n]*", "", text)
    return text


def parse_driver_ir(driver_ir: Path = DEFAULT_DRIVER_IR) -> tuple[list[tuple[int, str]], list[tuple[int, str]]]:
    """Return (spec_entries, unverified_entries) as lists of (cmd_byte, KEY_*)."""
    if not driver_ir.is_file():
        raise SidecarError(f"driver_ir.c not found: {driver_ir}")
    clean = _strip_c_comments(driver_ir.read_text(encoding="utf-8"))

    def extract(array_name: str) -> list[tuple[int, str]]:
        m = re.search(_ARRAY_RE_TMPL.format(name=array_name), clean, flags=re.S)
        if not m:
            raise SidecarError(f"{driver_ir}: could not find `{array_name}[]`")
        rows: list[tuple[int, str]] = []
        for cmd_tok, key_name in _ENTRY_RE.findall(m.group(1)):
            cmd = int(cmd_tok, 0)
            if not (0 <= cmd <= 0xFF):
                raise SidecarError(f"{driver_ir}: command {cmd_tok} out of 0..255 for {key_name}")
            rows.append((cmd, key_name))
        if not rows:
            raise SidecarError(f"{driver_ir}: `{array_name}[]` is empty")
        return rows

    spec = extract("k_spec_map")
    unverified = extract("k_unverified_map")

    seen_cmds: dict[int, str] = {}
    seen_keys: dict[str, int] = {}
    for cmd, key_name in spec + unverified:
        if key_name not in KEY_TO_VKEY_AND_NAMES:
            raise SidecarError(
                f"{driver_ir}: {key_name} has no AliSimulator VKEY entry in "
                "tools/gen_alisim_sidecar.py (add it to KEY_TO_VKEY_AND_NAMES)"
            )
        if cmd in seen_cmds:
            raise SidecarError(f"{driver_ir}: duplicate NEC cmd 0x{cmd:02X} ({seen_cmds[cmd]} vs {key_name})")
        if key_name in seen_keys:
            raise SidecarError(f"{driver_ir}: duplicate key {key_name} (0x{seen_keys[key_name]:02X} vs 0x{cmd:02X})")
        seen_cmds[cmd] = key_name
        seen_keys[key_name] = cmd
    return spec, unverified


def parse_fw_version(main_c: Path = DEFAULT_MAIN_C) -> str:
    if main_c.is_file():
        m = _VERSION_RE.search(main_c.read_text(encoding="utf-8"))
        if m:
            return m.group(1)
    return "unknown"


def file_hashes(path: Path) -> tuple[int, str, str]:
    """Return (size, sha1_hex, sha256_hex) for `path`."""
    if not path.is_file():
        raise SidecarError(f"image file not found: {path}")
    h1 = hashlib.sha1()
    h256 = hashlib.sha256()
    size = 0
    with path.open("rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 16), b""):
            size += len(chunk)
            h1.update(chunk)
            h256.update(chunk)
    return size, h1.hexdigest(), h256.hexdigest()


def build_key_maps(
    driver_ir: Path = DEFAULT_DRIVER_IR,
    nec_addr: int = DEFAULT_NEC_ADDR,
) -> tuple[dict[str, str], dict[str, int], list[tuple[int, str]], list[tuple[int, str]]]:
    spec, unverified = parse_driver_ir(driver_ir)
    table_pairs: list[tuple[int, str]] = []
    name_pairs: list[tuple[int, str]] = []
    for cmd, key_name in spec + unverified:
        vkey, names = KEY_TO_VKEY_AND_NAMES[key_name]
        ir16 = nec_to_ir16(nec_addr, cmd)
        if ir16_to_nec(ir16) != (nec_addr, cmd):
            raise SidecarError(f"internal round-trip failure for {key_name} 0x{cmd:02X}")
        table_pairs.append((vkey, f"0x{ir16:04X}"))
        for nm in names:
            name_pairs.append((vkey, nm))
    table_pairs.sort(key=lambda item: item[0])
    name_pairs.sort(key=lambda item: (item[0], item[1]))
    ir_key_table = {str(vk): code for vk, code in table_pairs}
    ir_key_names = {nm: vk for vk, nm in name_pairs}
    return ir_key_table, ir_key_names, spec, unverified


def build_sidecar(
    abs_path: Path,
    *,
    driver_ir: Path = DEFAULT_DRIVER_IR,
    main_c: Path = DEFAULT_MAIN_C,
    build_date: str | None = None,
    nec_addr: int = DEFAULT_NEC_ADDR,
) -> dict[str, object]:
    size, sha1_hex, sha256_hex = file_hashes(abs_path)
    ir_key_table, ir_key_names, spec, unverified = build_key_maps(driver_ir, nec_addr=nec_addr)
    version = parse_fw_version(main_c)
    date_str = (
        (build_date or "").strip()
        or os.environ.get("BUILD_DATE", "").strip()
        or dt.datetime.now(dt.timezone.utc).strftime("%Y-%m-%d")
    )
    spec_desc = ", ".join(f"{k.removeprefix('KEY_')}=0x{c:02X}" for c, k in spec)
    return {
        "file": abs_path.name,
        "device": {
            "brand": "AMS Networks",
            "model": "ALi M3510C / C3503C custom firmware (simulator profile)",
            "type": "DVB-S2",
            "board": "C3503C NCRC container (unverified on physical board)",
            "soc": "ALi M3510C / C3503C",
            "family": "C3503",
            "chipId": "0x3503",
            "demod": "unverified (not modelled)",
            "tuner": "unverified (not modelled)",
            "flash": "4 MiB SPI-NOR (NCRC container from vendor/dump202611220912.abs)",
            "panel": "CH455 MMIO mailbox hypothesis (0xB8070004, unverified)",
            "irCoding": "nec",
        },
        "image": {
            "kind": "repacked NCRC firmware image (simulator-only, do not flash)",
            "version": version,
            "date": date_str,
            "size": size,
            "sha1": sha1_hex,
            "sha256": sha256_hex,
            "layout": "ALi NCRC (bootloader 0x000000, maincode LZMA 0x022000 -> 0x80000200)",
        },
        "source": {
            "url": "",
            "site": "local repository build",
            "author": "ali_m3510c_fw/tools/gen_alisim_sidecar.py",
            "date": date_str,
            "login": False,
            "note": (
                f"Generated from drivers/driver_ir.c for AliSimulator remote input "
                f"(standard NEC addr 0x{nec_addr:02X}, inverted 0x{(~nec_addr) & 0xFF:02X}). "
                "Simulator-only build; do not flash to physical hardware."
            ),
        },
        "simulator": {
            "boots": True,
            "application": True,
            "display": True,
            "panelText": "",
            "nativeResolution": [720, 576],
            "displayAspect": [4, 3],
            "previewStretch": True,
            "remoteReadyText": "[boot] init complete",
            "note": (
                "Custom freestanding C99 firmware (ali_m3510c_fw). Sets device.irCoding='nec' "
                "so AliSimulator does not apply the C3503 'ext00' extended-NEC default "
                "(rejected by drivers/driver_ir.c complement verification), and supplies "
                "irKeyTable/irKeyNames because the firmware does not embed an ALi Libcore "
                f"8-byte struct ir_key_map_t table in RAM. Verified spec keys ({len(spec)}): "
                f"{spec_desc}. Unverified handset hypotheses ({len(unverified)}) come from "
                "k_unverified_map[] in drivers/driver_ir.c; unmapped GUI buttons are omitted."
            ),
            "irKeyTable": ir_key_table,
            "irKeyNames": ir_key_names,
        },
        "desc": [
            (
                "Custom freestanding C99 DVB-S2 firmware built from ali_m3510c_fw/ and "
                "repacked into the 4 MiB ALi NCRC container layout from "
                "vendor/dump202611220912.abs (C3503 variant 0xC000). Simulator/research build "
                "only; do not flash to a physical receiver without completing docs/BRINGUP.md."
            ),
            (
                "Keep this .abs.json file beside the .abs image (or in AliSimulator's dumps/ "
                "folder for SHA-256 auto-matching) so TV GUI remote buttons and keyboard "
                "shortcuts send standard NEC frames to the M6303 RLC FIFO at 0xB8018100."
            ),
        ],
    }


def write_sidecar(
    abs_path: Path,
    out_path: Path | None = None,
    *,
    driver_ir: Path = DEFAULT_DRIVER_IR,
    main_c: Path = DEFAULT_MAIN_C,
    build_date: str | None = None,
    nec_addr: int = DEFAULT_NEC_ADDR,
) -> Path:
    dest = out_path if out_path is not None else Path(str(abs_path) + ".json")
    data = build_sidecar(
        abs_path,
        driver_ir=driver_ir,
        main_c=main_c,
        build_date=build_date,
        nec_addr=nec_addr,
    )
    dest.parent.mkdir(parents=True, exist_ok=True)
    dest.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")
    return dest


def build_filename_profile(
    filename: str,
    *,
    flash_size: int = 4 * 1024 * 1024,
    driver_ir: Path = DEFAULT_DRIVER_IR,
    main_c: Path = DEFAULT_MAIN_C,
    build_date: str | None = None,
    nec_addr: int = DEFAULT_NEC_ADDR,
) -> dict[str, object]:
    """Build a reusable `simulator.autoMatchFilename` sidecar for newly compiled
    4 MiB C3503C builds carrying `filename` (e.g. `ali_m3510c_fw.abs`,
    `repacked.abs`).

    Deliberately leaves `image.sha1` empty and omits `image.sha256` so:
      * AliSimulator accepts any freshly rebuilt 4 MiB image with that basename
        (fail-closed to C3503C variant 0xC000 inside src/simulator.py), and
      * exact SHA-256 matching in `dump_catalog.matching_sidecar()` still points
        to the build's immutable `firmware_NNNN.abs.json` sidecar.
    """
    clean_name = Path(filename).name
    if not clean_name or clean_name != filename or not clean_name.lower().endswith((".abs", ".bin")):
        raise SidecarError(f"filename profile must be a bare .abs/.bin basename, got {filename!r}")
    ir_key_table, ir_key_names, spec, unverified = build_key_maps(driver_ir, nec_addr=nec_addr)
    version = parse_fw_version(main_c)
    date_str = (
        (build_date or "").strip()
        or os.environ.get("BUILD_DATE", "").strip()
        or dt.datetime.now(dt.timezone.utc).strftime("%Y-%m-%d")
    )
    spec_desc = ", ".join(f"{k.removeprefix('KEY_')}=0x{c:02X}" for c, k in spec)
    return {
        "file": clean_name,
        "device": {
            "brand": "AMS Networks",
            "model": "ALi M3510C / C3503C custom firmware (auto-match profile)",
            "type": "DVB-S2",
            "board": "C3503C NCRC container (unverified on physical board)",
            "soc": "ALi M3510C / C3503C",
            "family": "C3503",
            "chipId": "0x3503",
            "demod": "unverified (not modelled)",
            "tuner": "unverified (not modelled)",
            "flash": "4 MiB SPI-NOR (NCRC container from vendor/dump202611220912.abs)",
            "panel": "CH455 MMIO mailbox hypothesis (0xB8070004, unverified)",
            "irCoding": "nec",
        },
        "image": {
            "kind": "reusable auto-match profile for repacked 4 MiB NCRC builds (simulator-only)",
            "version": version,
            "date": date_str,
            "size": int(flash_size),
            "sha1": "",
            "layout": "ALi NCRC (bootloader 0x000000, maincode LZMA 0x022000 -> 0x80000200)",
        },
        "source": {
            "url": "",
            "site": "local repository build",
            "author": "ali_m3510c_fw/tools/gen_alisim_sidecar.py",
            "date": date_str,
            "login": False,
            "note": (
                f"Reusable auto-match sidecar for {clean_name} (C3503C variant 0xC000 only), "
                f"generated from drivers/driver_ir.c (standard NEC addr 0x{nec_addr:02X}, "
                f"inverted 0x{(~nec_addr) & 0xFF:02X}). Can also be selected manually via "
                "AliSimulator's JSON... button for any custom build filename."
            ),
        },
        "simulator": {
            "autoMatchFilename": clean_name,
            "boots": True,
            "application": True,
            "display": True,
            "panelText": "",
            "nativeResolution": [720, 576],
            "displayAspect": [4, 3],
            "previewStretch": True,
            "remoteReadyText": "[boot] init complete",
            "note": (
                f"Auto-matches any 4 MiB C3503C image named {clean_name} when placed in "
                "AliSimulator's dumps/ directory (adjacent <image>.abs.json always takes "
                "precedence). Sets device.irCoding='nec' and supplies irKeyTable/irKeyNames "
                f"parsed from drivers/driver_ir.c. Verified spec keys ({len(spec)}): "
                f"{spec_desc}. Unverified handset hypotheses ({len(unverified)}) come from "
                "k_unverified_map[]; unmapped GUI buttons are omitted."
            ),
            "irKeyTable": ir_key_table,
            "irKeyNames": ir_key_names,
        },
        "desc": [
            (
                f"Reusable AliSimulator profile for custom freestanding C99 builds named "
                f"{clean_name} (4 MiB ALi NCRC, C3503C variant 0xC000). Simulator/research "
                "only; do not flash to a physical receiver."
            ),
            (
                "Regenerated automatically from ali_m3510c_fw/drivers/driver_ir.c whenever a "
                "firmware image is packed, so newly compiled builds match without remote key "
                "errors. Exact per-build SHA-256 sidecars live beside this file as "
                "firmware_NNNN.abs.json."
            ),
        ],
    }


def write_filename_profile(
    filename: str,
    out_path: Path,
    *,
    flash_size: int = 4 * 1024 * 1024,
    driver_ir: Path = DEFAULT_DRIVER_IR,
    main_c: Path = DEFAULT_MAIN_C,
    build_date: str | None = None,
    nec_addr: int = DEFAULT_NEC_ADDR,
) -> Path:
    """Write a reusable `autoMatchFilename` profile, avoiding date-only churn."""
    data = build_filename_profile(
        filename,
        flash_size=flash_size,
        driver_ir=driver_ir,
        main_c=main_c,
        build_date=build_date,
        nec_addr=nec_addr,
    )
    if out_path.is_file() and build_date is None:
        try:
            existing = json.loads(out_path.read_text(encoding="utf-8"))
            if isinstance(existing, dict):
                prev_cmp = json.loads(json.dumps(existing))
                new_cmp = json.loads(json.dumps(data))
                for obj in (prev_cmp, new_cmp):
                    if isinstance(obj.get("image"), dict):
                        obj["image"].pop("date", None)
                    if isinstance(obj.get("source"), dict):
                        obj["source"].pop("date", None)
                if prev_cmp == new_cmp:
                    return out_path
        except (OSError, json.JSONDecodeError):
            pass
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")
    return out_path


def verify_filename_profile(
    sidecar_path: Path,
    expected_filename: str,
    *,
    flash_size: int = 4 * 1024 * 1024,
    driver_ir: Path | None = None,
    nec_addr: int = DEFAULT_NEC_ADDR,
) -> list[str]:
    """Validate a reusable `autoMatchFilename` profile sidecar."""
    issues: list[str] = []
    if not sidecar_path.is_file():
        return [f"missing auto-match sidecar: {sidecar_path.name}"]
    try:
        data = json.loads(sidecar_path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        return [f"{sidecar_path.name}: invalid JSON ({exc})"]
    if not isinstance(data, dict):
        return [f"{sidecar_path.name}: top-level value must be a JSON object"]

    for key, fields in SCHEMA.items():
        if key not in data:
            issues.append(f"{sidecar_path.name}: missing top-level key {key!r}")
        elif fields is not None:
            section = data.get(key)
            if not isinstance(section, dict):
                issues.append(f"{sidecar_path.name}: {key!r} must be an object")
            else:
                missing = [f for f in fields if f not in section]
                if missing:
                    issues.append(f"{sidecar_path.name}: {key!r} missing {', '.join(missing)}")
    extra = sorted(set(data) - set(SCHEMA))
    if extra:
        issues.append(f"{sidecar_path.name}: unknown top-level keys {extra}")

    if data.get("file") != expected_filename:
        issues.append(f"{sidecar_path.name}: file={data.get('file')!r} != {expected_filename!r}")
    image = data.get("image") if isinstance(data.get("image"), dict) else {}
    if image.get("size") != flash_size:
        issues.append(f"{sidecar_path.name}: image.size={image.get('size')} != {flash_size}")
    if image.get("sha1") != "" or "sha256" in image:
        issues.append(
            f"{sidecar_path.name}: auto-match profile must leave image.sha1='' and omit image.sha256"
        )
    device = data.get("device") if isinstance(data.get("device"), dict) else {}
    if device.get("irCoding") != "nec":
        issues.append(f"{sidecar_path.name}: device.irCoding={device.get('irCoding')!r} (expected 'nec')")
    sim = data.get("simulator") if isinstance(data.get("simulator"), dict) else {}
    if sim.get("remoteReadyText") != "[boot] init complete":
        issues.append(f"{sidecar_path.name}: simulator.remoteReadyText must match firmware init marker")
    if (sim.get("nativeResolution") != [720, 576] or sim.get("displayAspect") != [4, 3]
            or sim.get("previewStretch") is not True):
        issues.append(f"{sidecar_path.name}: expected PAL 720x576, 4:3 source, previewStretch=true")
    if sim.get("autoMatchFilename") != expected_filename:
        issues.append(
            f"{sidecar_path.name}: simulator.autoMatchFilename="
            f"{sim.get('autoMatchFilename')!r} != {expected_filename!r}"
        )
    key_table = sim.get("irKeyTable")
    key_names = sim.get("irKeyNames")
    if not isinstance(key_table, dict) or not key_table:
        issues.append(f"{sidecar_path.name}: simulator.irKeyTable missing or empty")
    if not isinstance(key_names, dict) or not key_names:
        issues.append(f"{sidecar_path.name}: simulator.irKeyNames missing or empty")
    if driver_ir is not None and not issues:
        exp_table, exp_names, _, _ = build_key_maps(driver_ir, nec_addr=nec_addr)
        if key_table != exp_table:
            issues.append(f"{sidecar_path.name}: simulator.irKeyTable out of sync with {driver_ir.name}")
        if key_names != exp_names:
            issues.append(f"{sidecar_path.name}: simulator.irKeyNames out of sync with {driver_ir.name}")
    return issues


def verify_sidecar(
    abs_path: Path,
    sidecar_path: Path | None = None,
    *,
    driver_ir: Path | None = None,
    nec_addr: int = DEFAULT_NEC_ADDR,
) -> list[str]:
    """Validate an `<image>.abs.json` sidecar against schema, hashes, and key map."""
    sc_path = sidecar_path if sidecar_path is not None else Path(str(abs_path) + ".json")
    issues: list[str] = []
    if not abs_path.is_file():
        return [f"missing image: {abs_path}"]
    if not sc_path.is_file():
        return [f"missing AliSimulator sidecar: {sc_path.name}"]
    try:
        data = json.loads(sc_path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        return [f"{sc_path.name}: invalid JSON ({exc})"]
    if not isinstance(data, dict):
        return [f"{sc_path.name}: top-level value must be a JSON object"]

    for key, fields in SCHEMA.items():
        if key not in data:
            issues.append(f"{sc_path.name}: missing top-level key {key!r}")
        elif fields is not None:
            section = data.get(key)
            if not isinstance(section, dict):
                issues.append(f"{sc_path.name}: {key!r} must be an object")
            else:
                missing = [f for f in fields if f not in section]
                if missing:
                    issues.append(f"{sc_path.name}: {key!r} missing {', '.join(missing)}")
    extra = sorted(set(data) - set(SCHEMA))
    if extra:
        issues.append(f"{sc_path.name}: unknown top-level keys {extra}")

    size, sha1_hex, sha256_hex = file_hashes(abs_path)
    image = data.get("image") if isinstance(data.get("image"), dict) else {}
    if image.get("size") != size:
        issues.append(f"{sc_path.name}: image.size={image.get('size')} != {size}")
    if str(image.get("sha1", "")).lower() != sha1_hex:
        issues.append(f"{sc_path.name}: image.sha1 mismatch")
    sha256_val = image.get("sha256")
    if not (isinstance(sha256_val, str) and len(sha256_val) == 64 and sha256_val.lower() == sha256_hex):
        issues.append(f"{sc_path.name}: image.sha256 mismatch")
    if data.get("file") != abs_path.name:
        issues.append(f"{sc_path.name}: file={data.get('file')!r} != {abs_path.name!r}")

    source = data.get("source") if isinstance(data.get("source"), dict) else {}
    if not source.get("url") and not source.get("note"):
        issues.append(f"{sc_path.name}: source needs url or note")

    desc = data.get("desc")
    if not (isinstance(desc, list) and desc and all(isinstance(p, str) and p.strip() for p in desc)):
        issues.append(f"{sc_path.name}: desc must be a non-empty list of strings")

    device = data.get("device") if isinstance(data.get("device"), dict) else {}
    if not device.get("soc"):
        issues.append(f"{sc_path.name}: device.soc empty")
    chip_id = device.get("chipId")
    if chip_id is not None and not re.fullmatch(r"0x[0-9A-Fa-f]{4}", str(chip_id)):
        issues.append(f"{sc_path.name}: device.chipId {chip_id!r} invalid")
    if device.get("irCoding") != "nec":
        issues.append(f"{sc_path.name}: device.irCoding={device.get('irCoding')!r} (expected 'nec')")

    sim = data.get("simulator") if isinstance(data.get("simulator"), dict) else {}
    if sim.get("remoteReadyText") != "[boot] init complete":
        issues.append(f"{sc_path.name}: simulator.remoteReadyText must match firmware init marker")
    if (sim.get("nativeResolution") != [720, 576] or sim.get("displayAspect") != [4, 3]
            or sim.get("previewStretch") is not True):
        issues.append(f"{sc_path.name}: expected PAL 720x576, 4:3 source, previewStretch=true")
    key_table = sim.get("irKeyTable")
    parsed_table: dict[int, int] = {}
    if not isinstance(key_table, dict) or not key_table:
        issues.append(f"{sc_path.name}: simulator.irKeyTable missing or empty")
    else:
        for vk_s, code_v in key_table.items():
            try:
                vk = int(vk_s, 10)
                code = int(code_v, 0) if isinstance(code_v, str) else int(code_v)
                if str(vk) != vk_s or not (0 <= vk <= 0xFF) or not (0 <= code <= 0xFFFF):
                    raise ValueError
                parsed_table[vk] = code
            except (TypeError, ValueError):
                issues.append(f"{sc_path.name}: bad irKeyTable entry {vk_s!r}: {code_v!r}")
                break

    key_names = sim.get("irKeyNames")
    if not isinstance(key_names, dict) or not key_names:
        issues.append(f"{sc_path.name}: simulator.irKeyNames missing or empty")
    else:
        for nm, vk in key_names.items():
            if not (isinstance(nm, str) and nm == nm.strip().upper() and nm):
                issues.append(f"{sc_path.name}: bad irKeyNames key {nm!r}")
                break
            if not (isinstance(vk, int) and not isinstance(vk, bool) and vk in parsed_table):
                issues.append(f"{sc_path.name}: irKeyNames[{nm!r}]={vk!r} missing from irKeyTable")
                break
        for core in ("MENU", "UP", "DOWN", "OK", "EXIT"):
            if core not in key_names:
                issues.append(f"{sc_path.name}: irKeyNames missing core key {core!r}")

    if driver_ir is not None and not issues:
        exp_table, exp_names, _, _ = build_key_maps(driver_ir, nec_addr=nec_addr)
        if key_table != exp_table:
            issues.append(f"{sc_path.name}: simulator.irKeyTable out of sync with {driver_ir.name}")
        if key_names != exp_names:
            issues.append(f"{sc_path.name}: simulator.irKeyNames out of sync with {driver_ir.name}")

    return issues


def selftest() -> int:
    # 1. Invertibility across all 256 command bytes for addr=0x00 and addr=0x02
    for addr in (0x00, 0x02, 0x7F, 0xFF):
        for cmd in range(256):
            assert ir16_to_nec(nec_to_ir16(addr, cmd)) == (addr, cmd)

    # 2. Parse actual drivers/driver_ir.c and verify the 5 spec-verified keys
    table, names, spec, unverified = build_key_maps(DEFAULT_DRIVER_IR)
    assert len(spec) == 5 and len(unverified) >= 20
    expected_spec = {"MENU": 0x09, "UP": 0x40, "DOWN": 0x19, "OK": 0x44, "EXIT": 0x45}
    for label, want_cmd in expected_spec.items():
        vk = names[label]
        addr, cmd = ir16_to_nec(int(table[str(vk)], 16))
        assert (addr, cmd) == (0x00, want_cmd), (label, addr, cmd, want_cmd)

    # 3. Round-trip write + verify + tamper detection in a temporary directory
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        img = root / "sample_0001.abs"
        img.write_bytes(b"NCRC-test-payload" * 64)
        sc = write_sidecar(img, build_date="2026-12-06")
        assert sc == root / "sample_0001.abs.json"
        sc_data = json.loads(sc.read_text(encoding="utf-8"))
        assert sc_data["simulator"]["remoteReadyText"] == "[boot] init complete"
        assert sc_data["simulator"]["nativeResolution"] == [720, 576]
        assert sc_data["simulator"]["displayAspect"] == [4, 3]
        assert sc_data["simulator"]["previewStretch"] is True
        assert verify_sidecar(img, sc, driver_ir=DEFAULT_DRIVER_IR) == []

        # Mutate image -> SHA mismatch caught
        img.write_bytes(b"MUTATED!!" + img.read_bytes()[9:])
        bad = verify_sidecar(img, sc)
        assert any("sha256" in m for m in bad) and any("sha1" in m for m in bad), bad

        # Bad irCoding -> caught
        sc_data = json.loads(sc.read_text(encoding="utf-8"))
        sc_data["device"]["irCoding"] = "ext00"
        sc.write_text(json.dumps(sc_data), encoding="utf-8")
        assert any("irCoding" in m for m in verify_sidecar(img, sc))

        # 4. Reusable autoMatchFilename profile write + verify + tamper check
        prof = write_filename_profile("repacked.abs", root / "repacked.abs.json", build_date="2026-12-06")
        assert verify_filename_profile(prof, "repacked.abs", driver_ir=DEFAULT_DRIVER_IR) == []
        assert verify_filename_profile(prof, "other.abs") != []

    print(
        f"selftest: PASS ({len(table)} VKEYs / {len(names)} button names parsed from "
        f"driver_ir.c, NEC round-trip & tamper checks ok)"
    )
    return 0


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--abs", type=Path, help="path to .abs firmware image")
    ap.add_argument("--out", type=Path, help="output .json path (default: <abs>.json)")
    ap.add_argument("--driver-ir", type=Path, default=DEFAULT_DRIVER_IR,
                    help="path to drivers/driver_ir.c")
    ap.add_argument("--main-c", type=Path, default=DEFAULT_MAIN_C,
                    help="path to main.c for FW_VERSION")
    ap.add_argument("--date", default=None, help="override YYYY-MM-DD image/source date")
    ap.add_argument("--verify", action="store_true", help="validate existing sidecar instead of writing")
    ap.add_argument("--check-sync", action="store_true",
                    help="with --verify, also require exact match against current drivers/driver_ir.c")
    ap.add_argument("--selftest", action="store_true", help="run self-tests")
    args = ap.parse_args(argv)

    try:
        if args.selftest:
            return selftest()
        if args.abs is None:
            ap.print_help()
            return 2
        if args.verify:
            issues = verify_sidecar(
                args.abs,
                args.out,
                driver_ir=args.driver_ir if args.check_sync else None,
            )
            if issues:
                for msg in issues:
                    print(f"FAIL: {msg}", file=sys.stderr)
                return 1
            sc = args.out if args.out is not None else Path(str(args.abs) + ".json")
            print(f"sidecar OK: {sc}")
            return 0
        out = write_sidecar(
            args.abs,
            args.out,
            driver_ir=args.driver_ir,
            main_c=args.main_c,
            build_date=args.date,
        )
        print(f"wrote AliSimulator sidecar: {out}")
        return 0
    except SidecarError as exc:
        print(f"sidecar error: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
