#!/usr/bin/env python3
"""Central AliSimulator sidecar registry & `dumps/` sync manager.

Maintains the visible top-level repository folder `alisimulator/sidecars/`:

  alisimulator/
    README.md
    sidecars/
      INDEX.md                   # auto-generated table of every registered sidecar
      firmware_0001.abs.json     # exact SHA-256 / SHA-1 match for builds/0001/firmware_0001.abs
      firmware_0002.abs.json     # auto-added whenever a new build is archived
      firmware.abs.json          # exact SHA-256 / SHA-1 match for downloads/firmware.abs (if present)
      ali_m3510c_fw.abs.json     # reusable autoMatchFilename profile (C3503C 0xC000)
      repacked.abs.json          # reusable autoMatchFilename profile (C3503C 0xC000)
      <user-custom>.json         # any user-added sidecars are preserved & listed too

And optionally syncs all sidecars (plus symlinks or copies of archived `.abs`
builds) straight into an AliSimulator installation's `dumps/` folder so:

  1. Every archived build and its sidecar appear in AliSimulator TV GUI's
     `Dump:` and `JSON:` dropdown menus.
  2. Opening any archived `.abs` from ANY path — even renamed — matches its
     exact `.abs.json` by SHA-256 (`dump_catalog.matching_sidecar()`).
  3. Opening any freshly compiled 4 MiB `ali_m3510c_fw.abs` or `repacked.abs`
     matches automatically via `simulator.autoMatchFilename` (fail-closed to
     C3503C variant `0xC000`) with zero remote-key errors.

Usage:
    # Refresh alisimulator/sidecars/ + INDEX.md (and sync cached build/.alisim if present):
    python3 ali_m3510c_fw/tools/sync_alisim_sidecars.py

    # Also sync into your own local AliSimulator_Repacked_Remote_App folder:
    python3 ali_m3510c_fw/tools/sync_alisim_sidecars.py --alisim-dir /path/to/AliSimulator_Repacked_Remote_App

    # On Windows without symlink privileges, copy the .abs files instead of symlinking:
    python3 ali_m3510c_fw/tools/sync_alisim_sidecars.py --alisim-dir C:\\AliSimulator --copy-builds

    # List every sidecar currently registered:
    python3 ali_m3510c_fw/tools/sync_alisim_sidecars.py --list

    # Verify every archived build & auto-match sidecar is present and valid:
    python3 ali_m3510c_fw/tools/sync_alisim_sidecars.py --verify

    # Self-test inside a temporary directory (called by `make check`):
    python3 ali_m3510c_fw/tools/sync_alisim_sidecars.py --selftest
"""
from __future__ import annotations

import argparse
import json
import os
import re
import shutil
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
FW_ROOT = HERE.parent
REPO_ROOT = FW_ROOT.parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))
import gen_alisim_sidecar  # noqa: E402

DEFAULT_SIDECARS_DIR = REPO_ROOT / "alisimulator" / "sidecars"
DEFAULT_BUILDS_DIR = FW_ROOT / "builds"
DEFAULT_DOWNLOADS_ABS = FW_ROOT / "downloads" / "firmware.abs"
DEFAULT_SCRATCH_ABS = FW_ROOT / "build" / "ali_m3510c_fw.abs"
DEFAULT_CACHED_ALISIM = FW_ROOT / "build" / ".alisim" / "AliSimulator_Repacked_Remote_App"

AUTO_MATCH_FILENAMES: tuple[str, ...] = ("ali_m3510c_fw.abs", "repacked.abs")
SEQ_RE = re.compile(r"^\d{4,}$")
MANAGED_MARKER = ".managed_sidecars.json"
DOWNLOADS_DEFAULT_DATE = "2026-12-05"


class SyncError(Exception):
    """Raised when sidecar syncing or verification fails."""


def _sanitize_md(text: str) -> str:
    return text.replace("|", "\\|").replace("\n", " ").strip()


def _list_seq_builds(builds_dir: Path) -> list[tuple[int, Path, str]]:
    """Return sorted [(seq_int, folder, abs_filename)] under `builds_dir`."""
    if not builds_dir.is_dir():
        return []
    out: list[tuple[int, Path, str]] = []
    for entry in builds_dir.iterdir():
        if entry.is_dir() and SEQ_RE.match(entry.name):
            mpath = entry / "manifest.json"
            abs_name = f"firmware_{entry.name}.abs"
            if mpath.is_file():
                try:
                    m = json.loads(mpath.read_text(encoding="utf-8"))
                    abs_name = str(m.get("abs_filename") or abs_name)
                except (OSError, json.JSONDecodeError):
                    pass
            if (entry / abs_name).is_file():
                out.append((int(entry.name), entry, abs_name))
    out.sort(key=lambda row: row[0])
    return out


def _copy_if_changed(src: Path, dst: Path) -> bool:
    raw = src.read_bytes()
    if dst.is_file() and not dst.is_symlink() and dst.read_bytes() == raw:
        return False
    if dst.is_symlink():
        dst.unlink()
    dst.parent.mkdir(parents=True, exist_ok=True)
    dst.write_bytes(raw)
    return True


def _link_or_copy_abs(src: Path, dst: Path, *, copy_mode: bool) -> str:
    """Place `src` at `dst` via relative symlink (or hardlink/copy fallback)."""
    src_real = src.resolve()
    if copy_mode:
        if dst.is_symlink():
            dst.unlink()
        if (
            dst.is_file()
            and dst.stat().st_size == src_real.stat().st_size
            and dst.stat().st_mtime_ns == src_real.stat().st_mtime_ns
        ):
            return "unchanged"
        shutil.copy2(src_real, dst)
        return "copied"

    # Prefer relative symlink so moves of the parent checkout still work.
    rel_target = os.path.relpath(src_real, dst.parent.resolve())
    if dst.is_symlink():
        if os.readlink(dst) == rel_target and dst.exists():
            return "unchanged"
        dst.unlink()
    elif dst.exists():
        try:
            if os.path.samefile(src_real, dst):
                return "unchanged"
        except OSError:
            pass
        dst.unlink()

    try:
        os.symlink(rel_target, dst)
        return "symlinked"
    except OSError:
        try:
            os.link(src_real, dst)
            return "hardlinked"
        except OSError:
            shutil.copy2(src_real, dst)
            return "copied"


def _summarize_core_keys(data: dict) -> str:
    sim = data.get("simulator") if isinstance(data.get("simulator"), dict) else {}
    tbl = sim.get("irKeyTable") if isinstance(sim.get("irKeyTable"), dict) else {}
    names = sim.get("irKeyNames") if isinstance(sim.get("irKeyNames"), dict) else {}
    parts: list[str] = []
    for key in ("MENU", "UP", "DOWN", "OK", "EXIT"):
        vk = names.get(key)
        code = tbl.get(str(vk)) if vk is not None else None
        if code is not None:
            try:
                ir16 = int(code, 0) if isinstance(code, str) else int(code)
                _addr, cmd = gen_alisim_sidecar.ir16_to_nec(ir16)
                parts.append(f"{key}=`0x{cmd:02X}`")
            except (TypeError, ValueError, gen_alisim_sidecar.SidecarError):
                pass
    return " ".join(parts) if parts else "—"


def _detect_alisim_dir(explicit: Path | None, *, default_cached: Path = DEFAULT_CACHED_ALISIM) -> Path | None:
    if explicit is not None:
        resolved = explicit.expanduser().resolve()
        # Allow pointing either at AliSimulator root or its src/ subdirectory.
        if (resolved / "simulator.py").is_file() and resolved.name == "src":
            return resolved.parent
        return resolved
    env_src = os.environ.get("ALISIM_SRC", "").strip()
    if env_src:
        p = Path(env_src).expanduser().resolve()
        if (p / "simulator.py").is_file():
            return p.parent
    if (default_cached / "src" / "simulator.py").is_file():
        return default_cached
    return None


def _rel_link(from_dir: Path, target: Path) -> str:
    return os.path.relpath(target.resolve(), from_dir.resolve()).replace("\\", "/")


def regenerate_index(
    sidecars_dir: Path,
    builds_dir: Path,
    *,
    downloads_abs: Path | None = DEFAULT_DOWNLOADS_ABS,
    auto_match_names: tuple[str, ...] = AUTO_MATCH_FILENAMES,
) -> Path:
    """Render `alisimulator/sidecars/INDEX.md` listing every sidecar JSON."""
    sidecars_dir.mkdir(parents=True, exist_ok=True)
    known_files: set[str] = set()

    build_rows: list[str] = []
    for _seq, folder, abs_name in _list_seq_builds(builds_dir):
        seq_str = folder.name
        sc_name = f"{abs_name}.json"
        sc_path = sidecars_dir / sc_name
        known_files.add(sc_name)
        if not sc_path.is_file():
            build_rows.append(
                f"| `{seq_str}` | `{sc_name}` (missing) | `{abs_name}` | — | — | — | — | — |"
            )
            continue
        data = json.loads(sc_path.read_text(encoding="utf-8"))
        dev = data.get("device") or {}
        img = data.get("image") or {}
        sim = data.get("simulator") or {}
        coding = str(dev.get("irCoding") or "?")
        n_vk = len(sim.get("irKeyTable") or {})
        n_nm = len(sim.get("irKeyNames") or {})
        sha256 = str(img.get("sha256") or "")[:12] or "—"
        date_s = str(img.get("date") or "—")
        label = "—"
        mpath = folder / "manifest.json"
        if mpath.is_file():
            try:
                m = json.loads(mpath.read_text(encoding="utf-8"))
                label = _sanitize_md(str(m.get("label") or "")) or "—"
            except (OSError, json.JSONDecodeError):
                pass
        img_rel = _rel_link(sidecars_dir, folder / abs_name)
        build_rows.append(
            f"| `{seq_str}` | [`{sc_name}`]({sc_name}) | [`{abs_name}`]({img_rel}) | "
            f"`{coding}` | {n_vk} VKEYs / {n_nm} names | `{sha256}` | {date_s} | {label} |"
        )

    prebuilt_rows: list[str] = []
    if downloads_abs is not None and downloads_abs.is_file():
        dl_sc_name = f"{downloads_abs.name}.json"
        dl_sc_path = sidecars_dir / dl_sc_name
        if dl_sc_path.is_file():
            known_files.add(dl_sc_name)
            data = json.loads(dl_sc_path.read_text(encoding="utf-8"))
            dev = data.get("device") or {}
            img = data.get("image") or {}
            sim = data.get("simulator") or {}
            img_rel = _rel_link(sidecars_dir, downloads_abs)
            prebuilt_rows.append(
                f"| [`{dl_sc_name}`]({dl_sc_name}) | [`{downloads_abs.name}`]({img_rel}) | "
                f"`{dev.get('irCoding', '?')}` | "
                f"{len(sim.get('irKeyTable') or {})} VKEYs / {len(sim.get('irKeyNames') or {})} names | "
                f"`{str(img.get('sha256') or '')[:12]}` | {img.get('date', '—')} |"
            )

    auto_rows: list[str] = []
    for fname in auto_match_names:
        sc_name = f"{fname}.json"
        sc_path = sidecars_dir / sc_name
        known_files.add(sc_name)
        if not sc_path.is_file():
            continue
        data = json.loads(sc_path.read_text(encoding="utf-8"))
        dev = data.get("device") or {}
        img = data.get("image") or {}
        sim = data.get("simulator") or {}
        auto_rows.append(
            f"| [`{sc_name}`]({sc_name}) | `{sim.get('autoMatchFilename', fname)}` | "
            f"`{dev.get('irCoding', '?')}` | "
            f"{len(sim.get('irKeyTable') or {})} VKEYs / {len(sim.get('irKeyNames') or {})} names | "
            f"{_summarize_core_keys(data)} | {img.get('date', '—')} |"
        )

    custom_rows: list[str] = []
    for p in sorted(sidecars_dir.glob("*.json"), key=lambda x: x.name.lower()):
        if p.name in known_files:
            continue
        try:
            data = json.loads(p.read_text(encoding="utf-8"))
            dev = data.get("device") if isinstance(data.get("device"), dict) else {}
            img = data.get("image") if isinstance(data.get("image"), dict) else {}
            sim = data.get("simulator") if isinstance(data.get("simulator"), dict) else {}
            target = str(data.get("file") or "—")
            coding = str(dev.get("irCoding") or "?")
            match_mode = (
                f"filename `{sim['autoMatchFilename']}`"
                if sim.get("autoMatchFilename")
                else (f"SHA-256 `{str(img['sha256'])[:12]}`" if img.get("sha256")
                      else (f"SHA-1 `{str(img['sha1'])[:12]}`" if img.get("sha1") else "manual (`JSON...`)"))
            )
            keys_str = f"{len(sim.get('irKeyTable') or {})} VKEYs / {len(sim.get('irKeyNames') or {})} names"
        except (OSError, json.JSONDecodeError):
            target, coding, match_mode, keys_str = "invalid JSON", "?", "—", "—"
        custom_rows.append(
            f"| [`{p.name}`]({p.name}) | `{_sanitize_md(target)}` | `{coding}` | {keys_str} | {match_mode} |"
        )

    total = len([p for p in sidecars_dir.glob("*.json")])
    lines = [
        "# AliSimulator sidecar registry",
        "",
        "Generated by `ali_m3510c_fw/tools/sync_alisim_sidecars.py` — do not edit by hand.",
        "",
        f"Total registered sidecars: **{total}** "
        f"(**{len(build_rows)}** numbered build(s), "
        f"**{len(prebuilt_rows)}** prebuilt reference(s), "
        f"**{len(auto_rows)}** reusable auto-match profile(s), "
        f"**{len(custom_rows)}** custom user sidecar(s)).",
        "",
        "> Every time a new 4 MiB `.abs` image is built (`make full`, `make alisim`, or `make abs`),",
        "> its sidecar is generated automatically from `ali_m3510c_fw/drivers/driver_ir.c`, saved beside",
        "> the `.abs`, copied here, and synced into AliSimulator's `dumps/` folder so `MENU` and remote",
        "> buttons work immediately without a `no remote key table` error.",
        "",
        "## 1. Per-build sidecars (exact SHA-256 / SHA-1 match — works even if renamed)",
        "",
    ]
    if build_rows:
        lines.extend([
            "| # | Sidecar JSON | Target 4 MiB `.abs` | IR coding | Remote keys | SHA-256 (prefix) | Date | Label |",
            "|---|---|---|---|---|---|---|---|",
            *build_rows,
            "",
        ])
    else:
        lines.extend(["_No numbered builds archived yet._", ""])

    lines.extend([
        "## 2. Reusable auto-match profiles (matches newly compiled C3503C builds by filename)",
        "",
        "Drop these in `AliSimulator/dumps/` (or run `make -C ali_m3510c_fw alisim-sync`) so any newly",
        "compiled 4 MiB C3503C (`0xC000`) image named `ali_m3510c_fw.abs` or `repacked.abs` matches",
        "automatically without changing hashes — or select either file manually via AliSimulator's **`JSON...`** button.",
        "",
    ])
    if auto_rows:
        lines.extend([
            "| Sidecar JSON | Auto-match filename | IR coding | Remote keys | Verified spec keys | Date |",
            "|---|---|---|---|---|---|",
            *auto_rows,
            "",
        ])
    else:
        lines.extend(["_No auto-match profiles generated yet._", ""])

    if prebuilt_rows:
        lines.extend([
            "## 3. Prebuilt reference image sidecar (exact SHA-256 match)",
            "",
            "| Sidecar JSON | Target 4 MiB `.abs` | IR coding | Remote keys | SHA-256 (prefix) | Date |",
            "|---|---|---|---|---|---|",
            *prebuilt_rows,
            "",
        ])

    if custom_rows:
        sec_num = 4 if prebuilt_rows else 3
        lines.extend([
            f"## {sec_num}. Custom / user-added sidecars",
            "",
            "| Sidecar JSON | Declared `file` | IR coding | Remote keys | Match mode |",
            "|---|---|---|---|---|",
            *custom_rows,
            "",
        ])

    lines.extend([
        "## Core remote key map (standard NEC, address `0x00` / `~addr 0xFF`)",
        "",
        "- **Verified spec keys (`k_spec_map[]`):** `MENU=0x09`, `UP=0x40`, `DOWN=0x19`, `OK=0x44`, `EXIT=0x45`.",
        "- **Additional mapped keys (`k_unverified_map[]`, speculative handset hypotheses):**",
        "  `POWER`, `LEFT`, `RIGHT`, `VOL+`, `VOL-`, `CH+`, `CH-`, `MUTE`, `INFO`, `EPG`, `FAV`, `SAT`,",
        "  `AUDIO`, `LIST`, `TEXT`, `RED`, `GREEN`, `YELLOW`, `BLUE`, `0`–`9` (plus aliases `ENTER`, `BACK`).",
        "- **Intentionally omitted GUI buttons (absent in `driver_ir.c`):** `TVRADIO`, `RECALL`, `PAGE+`, `PAGE-`, `SUBTITLE`.",
        "",
        "See [`../README.md`](../README.md) for how to sync these into a local AliSimulator folder or launch `tv_gui.py`.",
        "",
    ])

    index_path = sidecars_dir / "INDEX.md"
    index_path.write_text("\n".join(lines), encoding="utf-8")
    return index_path


def sync_to_alisim_dumps(
    sidecars_dir: Path,
    alisim_dir: Path,
    builds_dir: Path,
    *,
    scratch_abs: Path | None = DEFAULT_SCRATCH_ABS,
    downloads_abs: Path | None = DEFAULT_DOWNLOADS_ABS,
    link_builds: bool = True,
    copy_builds: bool = False,
) -> dict[str, int]:
    """Copy all sidecars from `sidecars_dir` into `<alisim_dir>/dumps/` and
    optionally symlink/copy `.abs` images so both appear in `tv_gui.py` dropdowns."""
    if not alisim_dir.is_dir():
        raise SyncError(f"AliSimulator directory not found: {alisim_dir}")
    dumps_dir = alisim_dir / "dumps"
    dumps_dir.mkdir(parents=True, exist_ok=True)

    marker_path = dumps_dir / MANAGED_MARKER
    prev_managed: set[str] = set()
    if marker_path.is_file():
        try:
            prev_data = json.loads(marker_path.read_text(encoding="utf-8"))
            if isinstance(prev_data, dict) and isinstance(prev_data.get("files"), list):
                prev_managed = {str(x) for x in prev_data["files"]}
        except (OSError, json.JSONDecodeError):
            pass

    now_managed: set[str] = set()
    jsons_synced = 0
    for sc in sorted(sidecars_dir.glob("*.json"), key=lambda x: x.name.lower()):
        _copy_if_changed(sc, dumps_dir / sc.name)
        now_managed.add(sc.name)
        jsons_synced += 1

    images_linked = 0
    if link_builds:
        for _seq, folder, abs_name in _list_seq_builds(builds_dir):
            src_abs = folder / abs_name
            if src_abs.is_file():
                _link_or_copy_abs(src_abs, dumps_dir / abs_name, copy_mode=copy_builds)
                now_managed.add(abs_name)
                images_linked += 1
        if scratch_abs is not None and scratch_abs.is_file():
            _link_or_copy_abs(scratch_abs, dumps_dir / scratch_abs.name, copy_mode=copy_builds)
            now_managed.add(scratch_abs.name)
            images_linked += 1
        if (
            downloads_abs is not None
            and downloads_abs.is_file()
            and (sidecars_dir / f"{downloads_abs.name}.json").is_file()
        ):
            _link_or_copy_abs(downloads_abs, dumps_dir / downloads_abs.name, copy_mode=copy_builds)
            now_managed.add(downloads_abs.name)
            images_linked += 1

    # Remove only stale files that a previous sync placed here (never user files).
    stale_removed = 0
    for old_name in sorted(prev_managed - now_managed):
        if "/" in old_name or "\\" in old_name or old_name in ("", ".", "..", "README.md"):
            continue
        old_path = dumps_dir / old_name
        if old_path.is_symlink() or old_path.is_file():
            old_path.unlink()
            stale_removed += 1

    marker_path.write_text(
        json.dumps(
            {
                "note": "Files managed by ali_m3510c_fw/tools/sync_alisim_sidecars.py; user files outside this list are untouched.",
                "source": str(sidecars_dir.resolve()),
                "files": sorted(now_managed),
            },
            indent=2,
        )
        + "\n",
        encoding="utf-8",
    )
    return {
        "jsons": jsons_synced,
        "images": images_linked,
        "stale_removed": stale_removed,
    }


def sync_all(
    *,
    sidecars_dir: Path = DEFAULT_SIDECARS_DIR,
    builds_dir: Path = DEFAULT_BUILDS_DIR,
    downloads_abs: Path | None = DEFAULT_DOWNLOADS_ABS,
    scratch_abs: Path | None = DEFAULT_SCRATCH_ABS,
    driver_ir: Path = gen_alisim_sidecar.DEFAULT_DRIVER_IR,
    main_c: Path = gen_alisim_sidecar.DEFAULT_MAIN_C,
    alisim_dir: Path | None = None,
    sync_alisim: bool = True,
    link_builds: bool = True,
    copy_builds: bool = False,
    build_date: str | None = None,
    quiet: bool = False,
) -> dict[str, object]:
    """Refresh `alisimulator/sidecars/` + `INDEX.md`, and sync into AliSimulator `dumps/`."""
    sidecars_dir.mkdir(parents=True, exist_ok=True)
    build_count = 0
    for _seq, folder, abs_name in _list_seq_builds(builds_dir):
        abs_path = folder / abs_name
        adj_sc = folder / f"{abs_name}.json"
        if not adj_sc.is_file():
            sc_date = build_date
            mpath = folder / "manifest.json"
            if sc_date is None and mpath.is_file():
                try:
                    created = str(json.loads(mpath.read_text(encoding="utf-8")).get("created_utc") or "")
                    if len(created) >= 10:
                        sc_date = created[:10]
                except (OSError, json.JSONDecodeError):
                    pass
            gen_alisim_sidecar.write_sidecar(
                abs_path, adj_sc, driver_ir=driver_ir, main_c=main_c, build_date=sc_date
            )
        _copy_if_changed(adj_sc, sidecars_dir / f"{abs_name}.json")
        build_count += 1

    # Also keep an exact hash-matched sidecar for the historical prebuilt downloads/firmware.abs
    # without modifying anything inside downloads/.
    prebuilt_count = 0
    if downloads_abs is not None and downloads_abs.is_file():
        dl_sc = sidecars_dir / f"{downloads_abs.name}.json"
        if not dl_sc.is_file() or gen_alisim_sidecar.verify_sidecar(downloads_abs, dl_sc):
            gen_alisim_sidecar.write_sidecar(
                downloads_abs,
                dl_sc,
                driver_ir=driver_ir,
                main_c=main_c,
                build_date=build_date or DOWNLOADS_DEFAULT_DATE,
            )
        prebuilt_count = 1

    for fname in AUTO_MATCH_FILENAMES:
        gen_alisim_sidecar.write_filename_profile(
            fname,
            sidecars_dir / f"{fname}.json",
            driver_ir=driver_ir,
            main_c=main_c,
            build_date=build_date,
        )

    index_path = regenerate_index(
        sidecars_dir,
        builds_dir,
        downloads_abs=downloads_abs,
    )

    dumps_stats: dict[str, int] | None = None
    target_alisim = _detect_alisim_dir(alisim_dir) if sync_alisim else None
    if target_alisim is not None:
        dumps_stats = sync_to_alisim_dumps(
            sidecars_dir,
            target_alisim,
            builds_dir,
            scratch_abs=scratch_abs,
            downloads_abs=downloads_abs,
            link_builds=link_builds,
            copy_builds=copy_builds,
        )

    if not quiet:
        total_json = len(list(sidecars_dir.glob("*.json")))
        msg = (
            f"sidecars synced: {sidecars_dir} ({total_json} JSON file(s): "
            f"{build_count} build, {prebuilt_count} prebuilt, {len(AUTO_MATCH_FILENAMES)} auto-match)"
        )
        if dumps_stats is not None and target_alisim is not None:
            msg += (
                f" -> {target_alisim / 'dumps'} "
                f"({dumps_stats['jsons']} JSON, {dumps_stats['images']} image link(s))"
            )
        print(msg)

    return {
        "sidecars_dir": str(sidecars_dir),
        "index": str(index_path),
        "builds": build_count,
        "prebuilt": prebuilt_count,
        "auto_match": len(AUTO_MATCH_FILENAMES),
        "alisim_dir": str(target_alisim) if target_alisim is not None else None,
        "dumps_stats": dumps_stats,
    }


def verify_all(
    *,
    sidecars_dir: Path = DEFAULT_SIDECARS_DIR,
    builds_dir: Path = DEFAULT_BUILDS_DIR,
    downloads_abs: Path | None = DEFAULT_DOWNLOADS_ABS,
    driver_ir: Path = gen_alisim_sidecar.DEFAULT_DRIVER_IR,
) -> list[str]:
    """Return a list of validation errors for `alisimulator/sidecars/` (empty = OK)."""
    issues: list[str] = []
    if not sidecars_dir.is_dir():
        return [f"sidecars folder missing: {sidecars_dir}"]

    for _seq, folder, abs_name in _list_seq_builds(builds_dir):
        abs_path = folder / abs_name
        adj_sc = folder / f"{abs_name}.json"
        reg_sc = sidecars_dir / f"{abs_name}.json"
        if not reg_sc.is_file():
            issues.append(f"{sidecars_dir.name}: missing sidecar {reg_sc.name} for build #{folder.name}")
            continue
        issues.extend(gen_alisim_sidecar.verify_sidecar(abs_path, reg_sc))
        if adj_sc.is_file() and adj_sc.read_bytes() != reg_sc.read_bytes():
            issues.append(
                f"{reg_sc.name}: differs from builds/{folder.name}/{adj_sc.name} "
                "(run `make alisim-sync`)"
            )

    if downloads_abs is not None and downloads_abs.is_file():
        dl_sc = sidecars_dir / f"{downloads_abs.name}.json"
        if dl_sc.is_file():
            issues.extend(gen_alisim_sidecar.verify_sidecar(downloads_abs, dl_sc))
        else:
            issues.append(f"{sidecars_dir.name}: missing prebuilt sidecar {dl_sc.name}")

    for fname in AUTO_MATCH_FILENAMES:
        prof = sidecars_dir / f"{fname}.json"
        issues.extend(
            gen_alisim_sidecar.verify_filename_profile(prof, fname, driver_ir=driver_ir)
        )

    index_path = sidecars_dir / "INDEX.md"
    if not index_path.is_file():
        issues.append(f"{sidecars_dir.name}: missing INDEX.md")
        index_text = ""
    else:
        index_text = index_path.read_text(encoding="utf-8")

    for p in sorted(sidecars_dir.glob("*.json"), key=lambda x: x.name.lower()):
        try:
            data = json.loads(p.read_text(encoding="utf-8"))
            if not isinstance(data, dict):
                issues.append(f"{p.name}: top-level value must be a JSON object")
        except (OSError, json.JSONDecodeError) as exc:
            issues.append(f"{p.name}: invalid JSON ({exc})")
        if index_text and p.name not in index_text:
            issues.append(f"INDEX.md: does not list {p.name} (run `make alisim-sync`)")

    return issues


def list_sidecars(sidecars_dir: Path = DEFAULT_SIDECARS_DIR) -> int:
    if not sidecars_dir.is_dir():
        print(f"(missing folder: {sidecars_dir})")
        return 1
    files = sorted(sidecars_dir.glob("*.json"), key=lambda x: x.name.lower())
    print(f"AliSimulator sidecars in {sidecars_dir} ({len(files)} file(s)):")
    for p in files:
        try:
            d = json.loads(p.read_text(encoding="utf-8"))
            dev = d.get("device") or {}
            img = d.get("image") or {}
            sim = d.get("simulator") or {}
            coding = dev.get("irCoding", "?")
            nv = len(sim.get("irKeyTable") or {})
            nn = len(sim.get("irKeyNames") or {})
            if sim.get("autoMatchFilename"):
                mode = f"autoMatchFilename={sim['autoMatchFilename']}"
            elif img.get("sha256"):
                mode = f"sha256={img['sha256'][:12]}..."
            elif img.get("sha1"):
                mode = f"sha1={img['sha1'][:12]}..."
            else:
                mode = "manual"
            print(f"  - {p.name:<26} ir={coding:<5} keys={nv:2d}/{nn:2d}  ({mode})")
        except (OSError, json.JSONDecodeError) as exc:
            print(f"  - {p.name:<26} INVALID JSON: {exc}")
    return 0


def selftest() -> int:
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        builds = root / "builds"
        sidecars = root / "alisimulator" / "sidecars"
        alisim = root / "AliSimulator"
        (alisim / "src").mkdir(parents=True)
        (alisim / "src" / "simulator.py").write_text("# mock\n", encoding="utf-8")
        (alisim / "dumps").mkdir(parents=True)
        user_dump = alisim / "dumps" / "user_existing.json"
        user_dump.write_text('{"keep": true}\n', encoding="utf-8")

        def make_build(seq: str, marker: bytes) -> Path:
            f = builds / seq
            f.mkdir(parents=True)
            img = f / f"firmware_{seq}.abs"
            buf = bytearray(b"\xff" * 4096)
            buf[12:16] = b"NCRC"
            buf[64:64 + len(marker)] = marker
            img.write_bytes(buf)
            (f / "manifest.json").write_text(
                json.dumps({"seq": int(seq), "abs_filename": img.name, "created_utc": "2026-12-06T00:00:00Z", "label": f"b{seq}"}),
                encoding="utf-8",
            )
            gen_alisim_sidecar.write_sidecar(img, build_date="2026-12-06")
            return img

        make_build("0001", b"one")
        make_build("0002", b"two")
        sidecars.mkdir(parents=True)
        custom = sidecars / "custom_box.abs.json"
        custom.write_text(json.dumps({"file": "custom_box.abs", "device": {"irCoding": "nec"}}), encoding="utf-8")

        res = sync_all(
            sidecars_dir=sidecars,
            builds_dir=builds,
            downloads_abs=None,
            scratch_abs=None,
            alisim_dir=alisim,
            build_date="2026-12-06",
            quiet=True,
        )
        assert res["builds"] == 2
        assert (sidecars / "firmware_0001.abs.json").is_file()
        assert (sidecars / "firmware_0002.abs.json").is_file()
        assert (sidecars / "ali_m3510c_fw.abs.json").is_file()
        assert (sidecars / "repacked.abs.json").is_file()
        assert custom.is_file()  # user-added file preserved
        idx = (sidecars / "INDEX.md").read_text(encoding="utf-8")
        for expected in ("firmware_0001.abs.json", "firmware_0002.abs.json",
                         "ali_m3510c_fw.abs.json", "repacked.abs.json", "custom_box.abs.json"):
            assert expected in idx, f"missing {expected} in INDEX.md"
            assert (alisim / "dumps" / expected).is_file(), f"missing {expected} in dumps/"
        assert (alisim / "dumps" / "firmware_0001.abs").exists()
        assert (alisim / "dumps" / "firmware_0002.abs").exists()
        assert user_dump.is_file()  # unmanaged file in dumps/ untouched

        # Copy mode (Windows fallback) also works
        sync_to_alisim_dumps(sidecars, alisim, builds, scratch_abs=None, downloads_abs=None, copy_builds=True)
        assert not (alisim / "dumps" / "firmware_0001.abs").is_symlink()
        assert (alisim / "dumps" / "firmware_0001.abs").is_file()

        # Verify passes, and catches divergence between builds/ and sidecars/
        assert verify_all(sidecars_dir=sidecars, builds_dir=builds, downloads_abs=None) == []
        (sidecars / "firmware_0001.abs.json").write_text('{"tampered": true}\n', encoding="utf-8")
        assert verify_all(sidecars_dir=sidecars, builds_dir=builds, downloads_abs=None) != []

    print("selftest: PASS (registry sync, auto-match profiles, user custom sidecar preservation, dumps/ link+copy, verify)")
    return 0


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--sidecars-dir", type=Path, default=DEFAULT_SIDECARS_DIR,
                    help="central sidecar registry folder (default: alisimulator/sidecars)")
    ap.add_argument("--builds-dir", type=Path, default=DEFAULT_BUILDS_DIR,
                    help="numbered firmware builds folder (default: ali_m3510c_fw/builds)")
    ap.add_argument("--alisim-dir", type=Path, default=None,
                    help="AliSimulator root (or src/) folder whose dumps/ directory to populate")
    ap.add_argument("--no-alisim-sync", action="store_true",
                    help="update alisimulator/sidecars/ only; do not touch any AliSimulator dumps/ folder")
    ap.add_argument("--no-link-builds", action="store_true",
                    help="copy sidecar JSON files into dumps/ without linking .abs images")
    ap.add_argument("--copy-builds", action="store_true",
                    help="copy .abs images into dumps/ instead of symlinking (useful on Windows)")
    ap.add_argument("--date", default=None, help="override YYYY-MM-DD for newly generated sidecars")
    ap.add_argument("--list", action="store_true", help="list registered sidecars and exit")
    ap.add_argument("--verify", action="store_true", help="verify all registered sidecars and exit")
    ap.add_argument("--selftest", action="store_true", help="run self-tests in a temporary directory")
    ap.add_argument("--quiet", action="store_true", help="suppress summary line on stdout")
    args = ap.parse_args(argv)

    try:
        if args.selftest:
            return selftest()
        if args.list:
            return list_sidecars(args.sidecars_dir)
        if args.verify:
            issues = verify_all(
                sidecars_dir=args.sidecars_dir,
                builds_dir=args.builds_dir,
            )
            if issues:
                for msg in issues:
                    print(f"FAIL: {msg}", file=sys.stderr)
                return 1
            n = len(list(args.sidecars_dir.glob("*.json")))
            print(f"sidecars OK — {n} AliSimulator sidecar(s) verified in {args.sidecars_dir}")
            return 0
        sync_all(
            sidecars_dir=args.sidecars_dir,
            builds_dir=args.builds_dir,
            alisim_dir=args.alisim_dir,
            sync_alisim=not args.no_alisim_sync,
            link_builds=not args.no_link_builds,
            copy_builds=args.copy_builds,
            build_date=args.date,
            quiet=args.quiet,
        )
        return 0
    except (SyncError, gen_alisim_sidecar.SidecarError) as exc:
        print(f"sync error: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
