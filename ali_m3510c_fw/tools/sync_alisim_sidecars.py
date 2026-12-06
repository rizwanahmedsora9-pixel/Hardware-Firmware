#!/usr/bin/env python3
"""Central AliSimulator bundle & sidecar sync manager.

Keeps the standalone, ready-to-run top-level `alisimulator/` folder always up
to date with every sidecar AND a real (non-symlink) copy of the latest compiled
4 MiB `.abs` firmware:

  alisimulator/
    README.md
    requirements.txt
    run_tv.py / run_tv.sh / run_tv.bat         # double-click / CLI launchers
    run_debugger.sh / run_debugger.bat         # step/register debugger GUI
    src/                                       # AliSimulator Python app (tv_gui.py, etc.)
    cpp/                                       # optional fast C++ emulator core
    dumps/
      LATEST.txt                               # filename auto-loaded on startup
      firmware_NNNN.abs                        # REAL 4 MiB copy of the latest build
      firmware_0001.abs.json ...               # exact SHA-256 sidecars for ALL builds
      firmware.abs.json                        # exact SHA-256 sidecar for downloads/firmware.abs
      ali_m3510c_fw.abs.json                   # reusable autoMatchFilename profile
      repacked.abs.json                        # reusable autoMatchFilename profile
    sidecars/
      INDEX.md                                 # auto-generated live table of all sidecars
      *.abs.json                               # tracked copy of every sidecar JSON

When you download `alisimulator/` alone and run `run_tv.bat` / `./run_tv.sh` /
`python3 run_tv.py` (or `python3 src/tv_gui.py` with no arguments), it
automatically loads the latest firmware from `dumps/LATEST.txt` with its exact
NEC remote sidecar so `MENU` and remote buttons work immediately without a
`no remote key table` error.

Usage:
    # Refresh alisimulator/sidecars/ + alisimulator/dumps/ (latest .abs + all sidecars):
    python3 ali_m3510c_fw/tools/sync_alisim_sidecars.py

    # Also sync into another external AliSimulator copy (links/copies all or latest):
    python3 ali_m3510c_fw/tools/sync_alisim_sidecars.py --alisim-dir /path/to/AliSimulator --copy-builds

    # List every registered sidecar & active auto-loaded firmware:
    python3 ali_m3510c_fw/tools/sync_alisim_sidecars.py --list

    # Verify alisimulator/ app files, LATEST.txt, latest .abs SHA-256, and all sidecars:
    python3 ali_m3510c_fw/tools/sync_alisim_sidecars.py --verify

    # Self-test inside a temporary directory (called by `make check`):
    python3 ali_m3510c_fw/tools/sync_alisim_sidecars.py --selftest
"""
from __future__ import annotations

import argparse
import hashlib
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

DEFAULT_ALISIM_DIR = REPO_ROOT / "alisimulator"
DEFAULT_SIDECARS_DIR = DEFAULT_ALISIM_DIR / "sidecars"
DEFAULT_BUILDS_DIR = FW_ROOT / "builds"
DEFAULT_DOWNLOADS_ABS = FW_ROOT / "downloads" / "firmware.abs"
DEFAULT_SCRATCH_ABS = FW_ROOT / "build" / "ali_m3510c_fw.abs"
DEFAULT_CACHED_ALISIM = FW_ROOT / "build" / ".alisim" / "AliSimulator_Repacked_Remote_App"

AUTO_MATCH_FILENAMES: tuple[str, ...] = ("ali_m3510c_fw.abs", "repacked.abs")
SEQ_RE = re.compile(r"^\d{4,}$")
MANAGED_MARKER = ".managed_sidecars.json"
LATEST_MARKER = "LATEST.txt"
DOWNLOADS_DEFAULT_DATE = "2026-12-05"


class SyncError(Exception):
    """Raised when sidecar or simulator bundle syncing fails."""


def _sanitize_md(text: str) -> str:
    return text.replace("|", "\\|").replace("\n", " ").strip()


def _sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 16), b""):
            h.update(chunk)
    return h.hexdigest()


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
    src_real = src.resolve()
    if dst.is_file() and not dst.is_symlink():
        if dst.stat().st_size == src_real.stat().st_size and _sha256_file(dst) == _sha256_file(src_real):
            return False
    if dst.is_symlink():
        dst.unlink()
    dst.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(src_real, dst)
    return True


def _link_or_copy_abs(src: Path, dst: Path, *, copy_mode: bool) -> str:
    """Place `src` at `dst` as a real copy (`copy_mode=True`) or relative symlink."""
    src_real = src.resolve()
    if copy_mode:
        changed = _copy_if_changed(src_real, dst)
        return "copied" if changed else "unchanged"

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
            shutil.copyfile(src_real, dst)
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


def _resolve_alisim_root(path: Path) -> Path:
    resolved = path.expanduser().resolve()
    if (resolved / "simulator.py").is_file() and resolved.name == "src":
        return resolved.parent
    return resolved


def _rel_link(from_dir: Path, target: Path) -> str:
    return os.path.relpath(target.resolve(), from_dir.resolve()).replace("\\", "/")


def _latest_build_info(builds_dir: Path, scratch_abs: Path | None = None) -> tuple[Path, str] | None:
    seq_builds = _list_seq_builds(builds_dir)
    if seq_builds:
        _seq, folder, abs_name = seq_builds[-1]
        return folder / abs_name, abs_name
    if scratch_abs is not None and scratch_abs.is_file():
        return scratch_abs, scratch_abs.name
    return None


def regenerate_index(
    sidecars_dir: Path,
    builds_dir: Path,
    *,
    downloads_abs: Path | None = DEFAULT_DOWNLOADS_ABS,
    auto_match_names: tuple[str, ...] = AUTO_MATCH_FILENAMES,
    latest_name: str | None = None,
) -> Path:
    """Render `alisimulator/sidecars/INDEX.md` listing every sidecar JSON."""
    sidecars_dir.mkdir(parents=True, exist_ok=True)
    known_files: set[str] = set()

    seq_builds = _list_seq_builds(builds_dir)
    if latest_name is None and seq_builds:
        latest_name = seq_builds[-1][2]

    build_rows: list[str] = []
    for _seq, folder, abs_name in seq_builds:
        seq_str = folder.name
        sc_name = f"{abs_name}.json"
        sc_path = sidecars_dir / sc_name
        known_files.add(sc_name)
        is_latest = (abs_name == latest_name)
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
        if is_latest:
            label = f"{label} **(auto-loaded)**" if label != "—" else "**(auto-loaded)**"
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

    total = len(list(sidecars_dir.glob("*.json")))
    latest_line = (
        f"Auto-loaded in `../dumps/`: **`{latest_name}`** (real 4 MiB copy, listed in `../dumps/{LATEST_MARKER}`)."
        if latest_name else
        "Auto-loaded in `../dumps/`: _none yet (run `make -C ali_m3510c_fw full`)._"
    )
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
        latest_line,
        "",
        "> Every time a new 4 MiB `.abs` image is built (`make full`, `make alisim`, or `make abs`),",
        "> its sidecar is generated automatically from `ali_m3510c_fw/drivers/driver_ir.c`, saved beside",
        "> the `.abs`, copied here and into `../dumps/`, and the latest `.abs` is copied into `../dumps/`",
        "> so starting `run_tv.bat` / `./run_tv.sh` / `python3 run_tv.py` auto-loads it with working remote keys.",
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
        "Mirrored into `../dumps/` automatically so any newly compiled 4 MiB C3503C (`0xC000`) image",
        "named `ali_m3510c_fw.abs` or `repacked.abs` matches automatically without changing hashes —",
        "and both appear directly in AliSimulator's **`JSON:`** dropdown.",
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
        "See [`../README.md`](../README.md) to launch AliSimulator.",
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
    copy_builds: bool = True,
    latest_only: bool = True,
    source_label: str = "alisimulator/sidecars",
) -> dict[str, object]:
    """Copy every sidecar from `sidecars_dir` into `<alisim_dir>/dumps/`, place
    the latest built `.abs` (or all builds if `latest_only=False`), and write
    `dumps/LATEST.txt` so `tv_gui.py` / `run_tv.py` auto-loads it on startup."""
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

    images_placed = 0
    latest_name: str | None = None
    latest = _latest_build_info(builds_dir, scratch_abs=scratch_abs)
    if latest is not None:
        latest_name = latest[1]

    if link_builds:
        if latest_only:
            if latest is not None:
                src_abs, abs_name = latest
                _link_or_copy_abs(src_abs, dumps_dir / abs_name, copy_mode=copy_builds)
                now_managed.add(abs_name)
                images_placed += 1
        else:
            for _seq, folder, abs_name in _list_seq_builds(builds_dir):
                src_abs = folder / abs_name
                if src_abs.is_file():
                    _link_or_copy_abs(src_abs, dumps_dir / abs_name, copy_mode=copy_builds)
                    now_managed.add(abs_name)
                    images_placed += 1
            if scratch_abs is not None and scratch_abs.is_file():
                _link_or_copy_abs(scratch_abs, dumps_dir / scratch_abs.name, copy_mode=copy_builds)
                now_managed.add(scratch_abs.name)
                images_placed += 1
            if (
                downloads_abs is not None
                and downloads_abs.is_file()
                and (sidecars_dir / f"{downloads_abs.name}.json").is_file()
            ):
                _link_or_copy_abs(downloads_abs, dumps_dir / downloads_abs.name, copy_mode=copy_builds)
                now_managed.add(downloads_abs.name)
                images_placed += 1

    latest_file = dumps_dir / LATEST_MARKER
    if latest_name is not None and (dumps_dir / latest_name).exists():
        desired_latest = f"{latest_name}\n"
        if not latest_file.is_file() or latest_file.read_text(encoding="utf-8") != desired_latest:
            latest_file.write_text(desired_latest, encoding="utf-8")
        now_managed.add(LATEST_MARKER)

    # Remove only stale files that a previous sync placed here (never user files).
    stale_removed = 0
    for old_name in sorted(prev_managed - now_managed):
        if "/" in old_name or "\\" in old_name or old_name in ("", ".", "..", "README.md"):
            continue
        old_path = dumps_dir / old_name
        if old_path.is_symlink() or old_path.is_file():
            old_path.unlink()
            stale_removed += 1

    marker_payload = (
        json.dumps(
            {
                "note": "Files managed by ali_m3510c_fw/tools/sync_alisim_sidecars.py; user files outside this list are untouched.",
                "source": source_label,
                "latest": latest_name,
                "files": sorted(now_managed),
            },
            indent=2,
        )
        + "\n"
    )
    if not marker_path.is_file() or marker_path.read_text(encoding="utf-8") != marker_payload:
        marker_path.write_text(marker_payload, encoding="utf-8")

    return {
        "jsons": jsons_synced,
        "images": images_placed,
        "latest": latest_name,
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
    copy_builds: bool = True,
    all_builds: bool = False,
    build_date: str | None = None,
    quiet: bool = False,
) -> dict[str, object]:
    """Refresh `alisimulator/sidecars/` + `INDEX.md`, and sync `dumps/`."""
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

    # Exact hash-matched sidecar for historical prebuilt downloads/firmware.abs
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

    latest_info = _latest_build_info(builds_dir, scratch_abs=scratch_abs)
    latest_name = latest_info[1] if latest_info else None

    index_path = regenerate_index(
        sidecars_dir,
        builds_dir,
        downloads_abs=downloads_abs,
        latest_name=latest_name,
    )

    # Always keep the standalone repo `alisimulator/dumps/` in sync when it exists,
    # using real file copies (never symlinks) and the single latest firmware image.
    targets: list[tuple[Path, bool, bool]] = []
    if sync_alisim:
        if alisim_dir is not None:
            targets.append((_resolve_alisim_root(alisim_dir), copy_builds, not all_builds))
        else:
            parent_app = sidecars_dir.parent
            if (parent_app / "src" / "simulator.py").is_file():
                targets.append((parent_app, True, not all_builds))
            env_src = os.environ.get("ALISIM_SRC", "").strip()
            if env_src:
                env_root = _resolve_alisim_root(Path(env_src))
                if env_root.is_dir() and all(env_root != t[0].resolve() for t in targets):
                    targets.append((env_root, copy_builds, not all_builds))
            if (
                (DEFAULT_CACHED_ALISIM / "src" / "simulator.py").is_file()
                and sidecars_dir.resolve() == DEFAULT_SIDECARS_DIR.resolve()
                and all(DEFAULT_CACHED_ALISIM.resolve() != t[0].resolve() for t in targets)
            ):
                targets.append((DEFAULT_CACHED_ALISIM, False, not all_builds))

    synced_targets: list[dict[str, object]] = []
    for t_root, t_copy, t_latest_only in targets:
        stats = sync_to_alisim_dumps(
            sidecars_dir,
            t_root,
            builds_dir,
            scratch_abs=scratch_abs,
            downloads_abs=downloads_abs,
            link_builds=link_builds,
            copy_builds=t_copy,
            latest_only=t_latest_only,
        )
        synced_targets.append({"dir": str(t_root), **stats})

    if not quiet:
        total_json = len(list(sidecars_dir.glob("*.json")))
        parts = [
            f"alisimulator synced: {total_json} sidecar(s) "
            f"({build_count} build, {prebuilt_count} prebuilt, {len(AUTO_MATCH_FILENAMES)} auto-match)"
        ]
        for st in synced_targets:
            lat = f", latest={st['latest']}" if st["latest"] else ""
            parts.append(f"-> {Path(str(st['dir'])) / 'dumps'} ({st['jsons']} JSON, {st['images']} .abs{lat})")
        print(" ".join(parts))

    return {
        "sidecars_dir": str(sidecars_dir),
        "index": str(index_path),
        "builds": build_count,
        "prebuilt": prebuilt_count,
        "auto_match": len(AUTO_MATCH_FILENAMES),
        "latest": latest_name,
        "targets": synced_targets,
    }


def verify_all(
    *,
    sidecars_dir: Path = DEFAULT_SIDECARS_DIR,
    builds_dir: Path = DEFAULT_BUILDS_DIR,
    downloads_abs: Path | None = DEFAULT_DOWNLOADS_ABS,
    driver_ir: Path = gen_alisim_sidecar.DEFAULT_DRIVER_IR,
    check_app_bundle: bool = True,
) -> list[str]:
    """Validate `alisimulator/` app files, `sidecars/`, `dumps/`, and `LATEST.txt`."""
    issues: list[str] = []
    if not sidecars_dir.is_dir():
        return [f"sidecars folder missing: {sidecars_dir}"]

    seq_builds = _list_seq_builds(builds_dir)
    for _seq, folder, abs_name in seq_builds:
        abs_path = folder / abs_name
        adj_sc = folder / f"{abs_name}.json"
        reg_sc = sidecars_dir / f"{abs_name}.json"
        if not reg_sc.is_file():
            issues.append(f"sidecars: missing {reg_sc.name} for build #{folder.name}")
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
            issues.append(f"sidecars: missing prebuilt sidecar {dl_sc.name}")

    for fname in AUTO_MATCH_FILENAMES:
        prof = sidecars_dir / f"{fname}.json"
        issues.extend(
            gen_alisim_sidecar.verify_filename_profile(prof, fname, driver_ir=driver_ir)
        )

    index_path = sidecars_dir / "INDEX.md"
    if not index_path.is_file():
        issues.append("sidecars: missing INDEX.md")
        index_text = ""
    else:
        index_text = index_path.read_text(encoding="utf-8")

    reg_jsons = sorted(sidecars_dir.glob("*.json"), key=lambda x: x.name.lower())
    for p in reg_jsons:
        try:
            data = json.loads(p.read_text(encoding="utf-8"))
            if not isinstance(data, dict):
                issues.append(f"{p.name}: top-level value must be a JSON object")
        except (OSError, json.JSONDecodeError) as exc:
            issues.append(f"{p.name}: invalid JSON ({exc})")
        if index_text and p.name not in index_text:
            issues.append(f"INDEX.md: does not list {p.name} (run `make alisim-sync`)")

    if check_app_bundle:
        app_root = sidecars_dir.parent
        for req in ("src/simulator.py", "src/tv_gui.py", "src/dump_catalog.py", "run_tv.py"):
            if not (app_root / req).is_file():
                issues.append(f"alisimulator bundle missing {req}")
        dumps_dir = app_root / "dumps"
        if not dumps_dir.is_dir():
            issues.append("alisimulator bundle missing dumps/")
        else:
            for p in reg_jsons:
                dp = dumps_dir / p.name
                if not dp.is_file() or dp.is_symlink():
                    issues.append(f"dumps/{p.name}: missing or symlink (must be a real file)")
                elif dp.read_bytes() != p.read_bytes():
                    issues.append(f"dumps/{p.name}: out of sync with sidecars/{p.name} (run `make alisim-sync`)")
            if seq_builds:
                _seq, latest_folder, latest_name = seq_builds[-1]
                latest_marker = dumps_dir / LATEST_MARKER
                if not latest_marker.is_file():
                    issues.append(f"dumps/{LATEST_MARKER}: missing")
                elif latest_marker.read_text(encoding="utf-8").strip() != latest_name:
                    issues.append(
                        f"dumps/{LATEST_MARKER}: points to "
                        f"{latest_marker.read_text(encoding='utf-8').strip()!r}, expected {latest_name!r}"
                    )
                bundled_abs = dumps_dir / latest_name
                src_abs = latest_folder / latest_name
                if not bundled_abs.is_file() or bundled_abs.is_symlink():
                    issues.append(f"dumps/{latest_name}: missing or symlink (must be a real 4 MiB file)")
                elif _sha256_file(bundled_abs) != _sha256_file(src_abs):
                    issues.append(
                        f"dumps/{latest_name}: SHA-256 differs from builds/{latest_folder.name}/{latest_name}"
                    )

    return issues


def list_sidecars(sidecars_dir: Path = DEFAULT_SIDECARS_DIR) -> int:
    if not sidecars_dir.is_dir():
        print(f"(missing folder: {sidecars_dir})")
        return 1
    app_root = sidecars_dir.parent
    latest_marker = app_root / "dumps" / LATEST_MARKER
    if latest_marker.is_file():
        lat = latest_marker.read_text(encoding="utf-8").strip()
        lat_ok = (app_root / "dumps" / lat).is_file()
        print(f"Auto-loaded firmware in {app_root / 'dumps'}: {lat} ({'present' if lat_ok else 'MISSING'})")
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
        alisim = root / "alisimulator"
        sidecars = alisim / "sidecars"
        (alisim / "src").mkdir(parents=True)
        for stub in ("simulator.py", "tv_gui.py", "dump_catalog.py"):
            (alisim / "src" / stub).write_text("# mock\n", encoding="utf-8")
        (alisim / "run_tv.py").write_text("# mock\n", encoding="utf-8")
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
        sidecars.mkdir(parents=True)
        custom = sidecars / "custom_box.abs.json"
        custom.write_text(json.dumps({"file": "custom_box.abs", "device": {"irCoding": "nec"}}), encoding="utf-8")

        sync_all(sidecars_dir=sidecars, builds_dir=builds, downloads_abs=None, scratch_abs=None,
                 build_date="2026-12-06", quiet=True)
        assert (alisim / "dumps" / "LATEST.txt").read_text(encoding="utf-8").strip() == "firmware_0001.abs"
        assert (alisim / "dumps" / "firmware_0001.abs").is_file()
        assert not (alisim / "dumps" / "firmware_0001.abs").is_symlink()
        assert verify_all(sidecars_dir=sidecars, builds_dir=builds, downloads_abs=None) == []

        # New build 0002 arrives -> dumps/ swaps .abs to real copy of 0002, keeps BOTH 0001 & 0002 sidecars!
        make_build("0002", b"two")
        sync_all(sidecars_dir=sidecars, builds_dir=builds, downloads_abs=None, scratch_abs=None,
                 build_date="2026-12-06", quiet=True)
        assert (alisim / "dumps" / "LATEST.txt").read_text(encoding="utf-8").strip() == "firmware_0002.abs"
        assert (alisim / "dumps" / "firmware_0002.abs").is_file()
        assert not (alisim / "dumps" / "firmware_0002.abs").is_symlink()
        assert not (alisim / "dumps" / "firmware_0001.abs").exists()  # old managed copy retired cleanly
        assert (alisim / "dumps" / "firmware_0001.abs.json").is_file()  # historical sidecar KEPT!
        assert (alisim / "dumps" / "firmware_0002.abs.json").is_file()
        assert (alisim / "dumps" / "ali_m3510c_fw.abs.json").is_file()
        assert (alisim / "dumps" / "repacked.abs.json").is_file()
        assert (alisim / "dumps" / "custom_box.abs.json").is_file()
        assert user_dump.is_file()  # unmanaged user file untouched
        assert verify_all(sidecars_dir=sidecars, builds_dir=builds, downloads_abs=None) == []

        # Tamper detection on dumps/ latest .abs and sidecar
        (alisim / "dumps" / "firmware_0002.abs").write_bytes(b"\x00" * 4096)
        assert verify_all(sidecars_dir=sidecars, builds_dir=builds, downloads_abs=None) != []
        sync_all(sidecars_dir=sidecars, builds_dir=builds, downloads_abs=None, scratch_abs=None,
                 build_date="2026-12-06", quiet=True)
        assert verify_all(sidecars_dir=sidecars, builds_dir=builds, downloads_abs=None) == []
        (sidecars / "firmware_0001.abs.json").write_text('{"tampered": true}\n', encoding="utf-8")
        assert verify_all(sidecars_dir=sidecars, builds_dir=builds, downloads_abs=None) != []

    print("selftest: PASS (standalone bundle sync, latest .abs roll-forward, historical/custom sidecars kept, verify)")
    return 0


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--sidecars-dir", type=Path, default=DEFAULT_SIDECARS_DIR,
                    help="central sidecar registry folder (default: alisimulator/sidecars)")
    ap.add_argument("--builds-dir", type=Path, default=DEFAULT_BUILDS_DIR,
                    help="numbered firmware builds folder (default: ali_m3510c_fw/builds)")
    ap.add_argument("--alisim-dir", type=Path, default=None,
                    help="sync into a specific AliSimulator root (or src/) folder instead of default")
    ap.add_argument("--no-alisim-sync", action="store_true",
                    help="update alisimulator/sidecars/ only; do not touch dumps/")
    ap.add_argument("--no-link-builds", action="store_true",
                    help="copy sidecar JSON files into dumps/ without placing .abs images")
    ap.add_argument("--all-builds", action="store_true",
                    help="place every archived build into dumps/ instead of only the latest")
    ap.add_argument("--copy-builds", action="store_true", default=True,
                    help="copy real .abs files into dumps/ (default: enabled for standalone download)")
    ap.add_argument("--symlink-builds", dest="copy_builds", action="store_false",
                    help="symlink .abs files into an external --alisim-dir instead of copying")
    ap.add_argument("--date", default=None, help="override YYYY-MM-DD for newly generated sidecars")
    ap.add_argument("--list", action="store_true", help="list auto-loaded firmware & registered sidecars")
    ap.add_argument("--verify", action="store_true", help="verify standalone alisimulator/ bundle & sidecars")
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
            print(f"alisimulator OK — standalone app, latest .abs, and {n} sidecar(s) verified")
            return 0
        sync_all(
            sidecars_dir=args.sidecars_dir,
            builds_dir=args.builds_dir,
            alisim_dir=args.alisim_dir,
            sync_alisim=not args.no_alisim_sync,
            link_builds=not args.no_link_builds,
            copy_builds=args.copy_builds,
            all_builds=args.all_builds,
            build_date=args.date,
            quiet=args.quiet,
        )
        return 0
    except (SyncError, gen_alisim_sidecar.SidecarError) as exc:
        print(f"sync error: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
