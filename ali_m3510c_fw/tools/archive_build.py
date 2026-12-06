#!/usr/bin/env python3
"""Archive every compiled 4 MiB ALi NCRC .abs image with a sequential number.

Each archived build gets its own numbered folder under `ali_m3510c_fw/builds/`
(outside gitignored `build/`, so `make clean` never deletes saved builds):

    builds/
      README.md
      INDEX.md                   # auto-generated table of every saved build
      0001/
        firmware_0001.abs        # 4,194,304-byte NCRC image (simulator-only)
        firmware_0001.abs.json   # AliSimulator sidecar (NEC coding + remote map)
        firmware_0001.abs.sha256 # standard sha256sum sidecar
        manifest.json            # build provenance, hashes, CRC, AliSimulator summary
        alisim-report.json       # attached after Gate 6 / `make alisim`
        alisim-uart.log          # attached after Gate 6 / `make alisim`
        screens/                 # AliSimulator TV display captures (*-display.png)
      0002/
        firmware_0002.abs
        ...

Usage:
    # Archive a freshly packed 4 MiB NCRC .abs as the next sequence number:
    python3 tools/archive_build.py \
        --abs build/ali_m3510c_fw.abs \
        --manifest build/ali_m3510c_fw.abs.manifest.json \
        --label "baseline"

    # Attach AliSimulator evidence to the matching archived build:
    python3 tools/archive_build.py \
        --attach-alisim build/alisim-full \
        --abs build/ali_m3510c_fw.abs

    # Verify every archived build's size, NCRC header, and SHA-256 checksum:
    python3 tools/archive_build.py --verify

    # Regenerate builds/INDEX.md from existing manifest.json files:
    python3 tools/archive_build.py --index-only

    # Self-test inside a temporary directory (called by `make check`):
    python3 tools/archive_build.py --selftest
"""
from __future__ import annotations

import argparse
import datetime as dt
import hashlib
import json
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
FW_ROOT = HERE.parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))
import gen_alisim_sidecar  # noqa: E402
import sync_alisim_sidecars  # noqa: E402

DEFAULT_ARCHIVE_DIR = FW_ROOT / "builds"
DEFAULT_POINTER = FW_ROOT / "build" / ".last_archived.json"

FLASH_SIZE = 4 * 1024 * 1024  # 4,194,304 bytes
NCRC_MAGIC = b"NCRC"
SEQ_RE = re.compile(r"^\d{4,}$")


class ArchiveError(Exception):
    """Raised when an input image or archive state fails validation."""


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 16), b""):
            h.update(chunk)
    return h.hexdigest()


def validate_abs(path: Path) -> tuple[int, str]:
    if not path.is_file():
        raise ArchiveError(f".abs file not found: {path}")
    size = path.stat().st_size
    if size != FLASH_SIZE:
        raise ArchiveError(
            f"{path} must be exactly 4 MiB ({FLASH_SIZE} bytes), got {size} bytes"
        )
    with path.open("rb") as fh:
        head = fh.read(16)
    if head[12:16] != NCRC_MAGIC:
        raise ArchiveError(
            f"{path} is not an ALi NCRC container (missing 'NCRC' at offset 12); "
            "refusing to archive flat/erased-bootloader images"
        )
    return size, sha256_file(path)


def list_seq_dirs(archive_dir: Path) -> list[tuple[int, Path]]:
    if not archive_dir.is_dir():
        return []
    found: list[tuple[int, Path]] = []
    for entry in archive_dir.iterdir():
        if entry.is_dir() and SEQ_RE.match(entry.name):
            found.append((int(entry.name), entry))
    found.sort(key=lambda item: item[0])
    return found


def next_seq(archive_dir: Path) -> int:
    existing = list_seq_dirs(archive_dir)
    return (existing[-1][0] + 1) if existing else 1


def git_info(cwd: Path) -> dict[str, object]:
    def run_git(*args: str) -> str:
        try:
            cp = subprocess.run(
                ["git", *args], cwd=cwd, text=True, capture_output=True, timeout=5
            )
            return cp.stdout.strip() if cp.returncode == 0 else ""
        except Exception:
            return ""

    branch = run_git("rev-parse", "--abbrev-ref", "HEAD") or "unknown"
    commit = run_git("rev-parse", "--short", "HEAD") or "unknown"
    dirty = bool(run_git("status", "--porcelain", "--", "main.c", "boot", "os", "drivers", "app", "net", "linker.ld"))
    return {"branch": branch, "commit": commit, "firmware_dirty": dirty}


def sanitize_md(text: str) -> str:
    return text.replace("|", "\\|").replace("\n", " ").strip()


def regenerate_index(archive_dir: Path) -> Path:
    archive_dir.mkdir(parents=True, exist_ok=True)
    rows: list[str] = []
    seq_dirs = list_seq_dirs(archive_dir)
    for seq, folder in seq_dirs:
        seq_str = folder.name
        mpath = folder / "manifest.json"
        if not mpath.is_file():
            rows.append(
                f"| `{seq_str}` | — | — | — | — | — | — | missing `manifest.json` |"
            )
            continue
        m = json.loads(mpath.read_text(encoding="utf-8"))
        created = str(m.get("created_utc", "—")).replace("T", " ").replace("Z", "")
        if len(created) > 16:
            created = created[:16]
        abs_name = m.get("abs_filename", f"firmware_{seq_str}.abs")
        abs_sha = str(m.get("abs_sha256", ""))[:12] or "—"
        repack = m.get("repack") or {}
        fw_bytes = repack.get("firmware_bytes")
        crc = repack.get("crc32_mpeg2", "—")
        fw_str = f"{fw_bytes:,} B" if isinstance(fw_bytes, int) else "—"
        git_meta = m.get("git") or {}
        rev = str(git_meta.get("commit", "—"))
        if git_meta.get("firmware_dirty"):
            rev += "*"
        label = sanitize_md(str(m.get("label") or "")) or "—"
        alisim = m.get("alisim")
        if isinstance(alisim, dict):
            sp = alisim.get("stages_passed", 0)
            st = alisim.get("stages_total", 0)
            ok = bool(alisim.get("ok"))
            tag = "PASS" if ok else "FAIL"
            keys = alisim.get("keys_summary")
            sim_str = f"**{tag}** ({sp}/{st}" + (f", {keys})" if keys else ")")
        else:
            sim_str = "pending"
        file_link = f"[`{abs_name}`]({seq_str}/{abs_name})"
        rows.append(
            f"| [`{seq_str}`]({seq_str}/) | {created} | `{rev}` | {file_link} | "
            f"`{abs_sha}` | {fw_str} / `{crc}` | {sim_str} | {label} |"
        )

    latest = seq_dirs[-1][1].name if seq_dirs else "none"
    lines = [
        "# Numbered 4 MiB firmware builds index",
        "",
        "Generated by `tools/archive_build.py` — do not edit by hand.",
        "",
        "> **Simulator / research builds only.** Every `firmware_NNNN.abs` is a repacked",
        "> 4 MiB ALi NCRC image (`4,194,304` B) built from `ali_m3510c_fw/` C sources.",
        "> **Do not flash** to a physical receiver without completing `docs/BRINGUP.md` §3–§4.",
        "",
        f"Total builds: **{len(seq_dirs)}** · latest: **`{latest}`**",
        "",
    ]
    if rows:
        lines.extend([
            "| # | Built (UTC) | Git rev | 4 MiB `.abs` file | SHA-256 (prefix) | Payload / MPEG-2 CRC | AliSimulator | Label |",
            "|---|---|---|---|---|---|---|---|",
            *rows,
            "",
        ])
    else:
        lines.extend([
            "_No builds archived yet. Run `make -C ali_m3510c_fw full` or `make -C ali_m3510c_fw abs`._",
            "",
        ])

    index_path = archive_dir / "INDEX.md"
    index_path.write_text("\n".join(lines), encoding="utf-8")
    return index_path


def archive_build(
    abs_path: Path,
    archive_dir: Path,
    manifest_src: Path | None = None,
    label: str = "",
    dedup: bool = False,
    pointer_path: Path | None = DEFAULT_POINTER,
) -> Path:
    size, abs_sha = validate_abs(abs_path)
    archive_dir.mkdir(parents=True, exist_ok=True)

    existing = list_seq_dirs(archive_dir)
    if dedup and existing:
        last_folder = existing[-1][1]
        last_manifest = last_folder / "manifest.json"
        if last_manifest.is_file():
            prev = json.loads(last_manifest.read_text(encoding="utf-8"))
            if prev.get("abs_sha256") == abs_sha:
                if pointer_path is not None:
                    pointer_path.parent.mkdir(parents=True, exist_ok=True)
                    pointer_path.write_text(
                        json.dumps({"seq": prev["seq"], "folder": str(last_folder), "abs_sha256": abs_sha}, indent=2) + "\n",
                        encoding="utf-8",
                    )
                print(f"archive: unchanged (matches build #{last_folder.name}, sha256 {abs_sha[:16]}...)")
                return last_folder

    seq = next_seq(archive_dir)
    seq_str = f"{seq:04d}"
    folder = archive_dir / seq_str
    folder.mkdir(parents=False, exist_ok=False)

    abs_name = f"firmware_{seq_str}.abs"
    dest_abs = folder / abs_name
    shutil.copyfile(abs_path, dest_abs)
    copied_sha = sha256_file(dest_abs)
    if copied_sha != abs_sha:
        shutil.rmtree(folder, ignore_errors=True)
        raise ArchiveError(f"copy verification failed for {dest_abs}")

    (folder / f"{abs_name}.sha256").write_text(
        f"{abs_sha}  {abs_name}\n", encoding="utf-8"
    )

    now_dt = dt.datetime.now(dt.timezone.utc)
    now_utc = now_dt.strftime("%Y-%m-%dT%H:%M:%SZ")
    sidecar_name = f"{abs_name}.json"
    try:
        gen_alisim_sidecar.write_sidecar(
            dest_abs,
            folder / sidecar_name,
            build_date=now_dt.strftime("%Y-%m-%d"),
        )
    except gen_alisim_sidecar.SidecarError as exc:
        shutil.rmtree(folder, ignore_errors=True)
        raise ArchiveError(f"failed to generate AliSimulator sidecar: {exc}") from exc

    repack_data: dict[str, object] = {}
    if manifest_src is not None and manifest_src.is_file():
        repack_data = json.loads(manifest_src.read_text(encoding="utf-8"))

    record = {
        "seq": seq,
        "seq_str": seq_str,
        "created_utc": now_utc,
        "label": label.strip(),
        "abs_filename": abs_name,
        "alisim_sidecar": sidecar_name,
        "abs_bytes": size,
        "abs_sha256": abs_sha,
        "container": "ALi NCRC 4 MiB (simulator/research only — do not flash)",
        "git": git_info(FW_ROOT),
        "repack": repack_data,
        "alisim": None,
    }
    (folder / "manifest.json").write_text(
        json.dumps(record, indent=2) + "\n", encoding="utf-8"
    )

    if pointer_path is not None:
        pointer_path.parent.mkdir(parents=True, exist_ok=True)
        pointer_path.write_text(
            json.dumps(
                {"seq": seq, "seq_str": seq_str, "folder": str(folder), "abs_sha256": abs_sha},
                indent=2,
            )
            + "\n",
            encoding="utf-8",
        )

    regenerate_index(archive_dir)
    if archive_dir.resolve() == DEFAULT_ARCHIVE_DIR.resolve():
        sync_alisim_sidecars.sync_all(builds_dir=archive_dir)
    print(f"archived build #{seq_str}: {dest_abs} (4 MiB, sha256 {abs_sha[:16]}...)")
    return folder


def _find_target_folder(
    archive_dir: Path,
    abs_sha: str | None,
    seq_override: str | None,
    pointer_path: Path | None,
) -> Path:
    if seq_override:
        norm = f"{int(seq_override):04d}" if seq_override.isdigit() else seq_override
        folder = archive_dir / norm
        if not (folder / "manifest.json").is_file():
            raise ArchiveError(f"archived build {norm!r} not found under {archive_dir}")
        m = json.loads((folder / "manifest.json").read_text(encoding="utf-8"))
        if abs_sha and m.get("abs_sha256") != abs_sha:
            raise ArchiveError(
                f"SHA-256 mismatch for build #{norm}: archived={m.get('abs_sha256', '')[:12]} "
                f"vs tested={abs_sha[:12]}"
            )
        return folder

    if pointer_path is not None and pointer_path.is_file():
        ptr = json.loads(pointer_path.read_text(encoding="utf-8"))
        folder = Path(ptr.get("folder", ""))
        mpath = folder / "manifest.json"
        if mpath.is_file():
            m = json.loads(mpath.read_text(encoding="utf-8"))
            if abs_sha is None or m.get("abs_sha256") == abs_sha:
                return folder

    if abs_sha:
        for _, folder in reversed(list_seq_dirs(archive_dir)):
            mpath = folder / "manifest.json"
            if mpath.is_file():
                m = json.loads(mpath.read_text(encoding="utf-8"))
                if m.get("abs_sha256") == abs_sha:
                    return folder

    raise ArchiveError(
        "no matching archived build found for AliSimulator results "
        "(run archive step first or pass --seq NNNN)"
    )


def attach_alisim(
    alisim_dir: Path,
    archive_dir: Path,
    abs_path: Path | None = None,
    seq_override: str | None = None,
    pointer_path: Path | None = DEFAULT_POINTER,
) -> Path:
    report_src = alisim_dir / "report.json"
    if not report_src.is_file():
        raise ArchiveError(f"AliSimulator report not found: {report_src}")

    abs_sha: str | None = None
    if abs_path is not None and abs_path.is_file():
        _, abs_sha = validate_abs(abs_path)

    folder = _find_target_folder(archive_dir, abs_sha, seq_override, pointer_path)
    report = json.loads(report_src.read_text(encoding="utf-8"))

    shutil.copyfile(report_src, folder / "alisim-report.json")
    uart_src = alisim_dir / "abs-uart.log"
    if uart_src.is_file():
        shutil.copyfile(uart_src, folder / "alisim-uart.log")

    screens_dir = folder / "screens"
    if screens_dir.exists():
        shutil.rmtree(screens_dir)
    display_pngs = sorted(alisim_dir.glob("abs-*-display.png"))
    saved_screens: list[str] = []
    if display_pngs:
        screens_dir.mkdir(parents=True, exist_ok=True)
        for png in display_pngs:
            shutil.copyfile(png, screens_dir / png.name)
            saved_screens.append(f"screens/{png.name}")

    stages = report.get("stages") or []
    stages_total = len(stages)
    stages_passed = sum(1 for s in stages if s.get("ok"))
    sidecars = report.get("sidecars") or []
    sidecar_fail = any(s.get("state") == "FAIL" for s in sidecars)
    keys_stage = next((s for s in stages if s.get("name") == "remote script (.abs)"), None)
    keys_summary = ""
    if keys_stage:
        m_keys = re.search(r"(\d+/\d+)\s+NEC keys", str(keys_stage.get("detail", "")))
        keys_summary = f"{m_keys.group(1)} keys" if m_keys else str(keys_stage.get("detail", ""))

    abs_img = (report.get("images") or {}).get("abs") or {}
    entry_exec = report.get("native_entry_execution") or {}
    shots = report.get("shots") or []
    boot_px = shots[0].get("display_nonblack") if shots else None

    mpath = folder / "manifest.json"
    manifest = json.loads(mpath.read_text(encoding="utf-8"))
    manifest["alisim"] = {
        "recorded_utc": dt.datetime.now(dt.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        "ok": (stages_total > 0 and stages_passed == stages_total and not sidecar_fail),
        "stages_passed": stages_passed,
        "stages_total": stages_total,
        "keys_summary": keys_summary,
        "family": abs_img.get("family"),
        "variant": f"0x{int(abs_img['variant']):04X}" if isinstance(abs_img.get("variant"), int) else None,
        "entry_matches_flat": entry_exec.get("matches_flat"),
        "boot_display_nonblack_px": boot_px,
        "sidecars": {s["name"]: s["state"] for s in sidecars if "name" in s and "state" in s},
        "files": {
            "report": "alisim-report.json",
            "uart_log": "alisim-uart.log" if (folder / "alisim-uart.log").is_file() else None,
            "screens": saved_screens,
        },
    }
    mpath.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")

    regenerate_index(archive_dir)
    status = "PASS" if manifest["alisim"]["ok"] else "FAIL"
    print(
        f"attached AliSimulator results to build #{folder.name}: "
        f"{status} ({stages_passed}/{stages_total} stages, {len(saved_screens)} display capture(s))"
    )
    return folder


def verify_archive(archive_dir: Path) -> int:
    seq_dirs = list_seq_dirs(archive_dir)
    problems: list[str] = []
    for seq, folder in seq_dirs:
        seq_str = folder.name
        mpath = folder / "manifest.json"
        if not mpath.is_file():
            problems.append(f"{seq_str}: missing manifest.json")
            continue
        m = json.loads(mpath.read_text(encoding="utf-8"))
        abs_name = m.get("abs_filename", f"firmware_{seq_str}.abs")
        abs_path = folder / abs_name
        sha_path = folder / f"{abs_name}.sha256"
        try:
            size, actual_sha = validate_abs(abs_path)
        except ArchiveError as exc:
            problems.append(f"{seq_str}: {exc}")
            continue
        if m.get("seq") != seq:
            problems.append(f"{seq_str}: manifest seq {m.get('seq')} != folder {seq}")
        if m.get("abs_bytes") != size or m.get("abs_sha256") != actual_sha:
            problems.append(f"{seq_str}: manifest size/SHA-256 mismatch")
        if not sha_path.is_file():
            problems.append(f"{seq_str}: missing {sha_path.name}")
        else:
            expected_line = f"{actual_sha}  {abs_name}"
            got_line = sha_path.read_text(encoding="utf-8").strip()
            if got_line != expected_line:
                problems.append(f"{seq_str}: .sha256 sidecar mismatch")
        sc_issues = gen_alisim_sidecar.verify_sidecar(abs_path, folder / f"{abs_name}.json")
        for issue in sc_issues:
            problems.append(f"{seq_str}: {issue}")

    if archive_dir.resolve() == DEFAULT_ARCHIVE_DIR.resolve():
        for issue in sync_alisim_sidecars.verify_all(builds_dir=archive_dir):
            problems.append(f"alisimulator/sidecars: {issue}")

    if problems:
        for p in problems:
            print(f"FAIL: {p}", file=sys.stderr)
        return 1
    print(f"archive OK — {len(seq_dirs)} numbered 4 MiB build(s) verified in {archive_dir}")
    return 0


def selftest() -> int:
    import contextlib
    import io

    with tempfile.TemporaryDirectory() as td, \
         contextlib.redirect_stdout(io.StringIO()), \
         contextlib.redirect_stderr(io.StringIO()):
        root = Path(td)
        arch = root / "builds"
        ptr = root / ".last_archived.json"

        def make_abs(name: str, marker: bytes) -> Path:
            buf = bytearray(b"\xff" * FLASH_SIZE)
            buf[12:16] = NCRC_MAGIC
            buf[0x22000:0x22000 + len(marker)] = marker
            p = root / name
            p.write_bytes(buf)
            return p

        # 1. Invalid size & non-NCRC rejected
        bad_size = root / "small.abs"
        bad_size.write_bytes(b"\x00" * 1024)
        for bad in (bad_size,):
            try:
                archive_build(bad, arch, pointer_path=ptr)
                raise AssertionError("small file should fail")
            except ArchiveError:
                pass
        bad_magic = root / "flat.bin"
        bad_magic.write_bytes(b"\xff" * FLASH_SIZE)
        try:
            archive_build(bad_magic, arch, pointer_path=ptr)
            raise AssertionError("non-NCRC file should fail")
        except ArchiveError:
            pass

        # 2. Sequential numbering 0001 -> 0002 -> gap -> 0004 (never reuses deleted numbers)
        a1 = make_abs("a1.abs", b"build-one")
        a2 = make_abs("a2.abs", b"build-two")
        m1 = root / "m1.json"
        m1.write_text(json.dumps({"firmware_bytes": 154000, "crc32_mpeg2": "0x12345678"}), encoding="utf-8")

        f1 = archive_build(a1, arch, manifest_src=m1, label="first", pointer_path=ptr)
        assert f1.name == "0001" and (f1 / "firmware_0001.abs").is_file()
        assert (f1 / "firmware_0001.abs.json").is_file()
        f2 = archive_build(a2, arch, label="second", pointer_path=ptr)
        assert f2.name == "0002" and (f2 / "firmware_0002.abs").is_file()
        assert (f2 / "firmware_0002.abs.json").is_file()
        f2_dedup = archive_build(a2, arch, dedup=True, pointer_path=ptr)
        assert f2_dedup.name == "0002"
        f3 = archive_build(a2, arch, dedup=False, pointer_path=ptr)
        assert f3.name == "0003"
        shutil.rmtree(f2)
        f4 = archive_build(a1, arch, pointer_path=ptr)
        assert f4.name == "0004"

        # 3. Attach AliSimulator results (matches SHA-256, rejects mismatch)
        sim_dir = root / "sim"
        sim_dir.mkdir()
        (sim_dir / "report.json").write_text(
            json.dumps({
                "stages": [
                    {"name": ".abs native boot", "ok": True, "detail": "ok"},
                    {"name": "remote script (.abs)", "ok": True, "detail": "6/6 NEC keys consumed"},
                ],
                "sidecars": [{"name": "display", "state": "OK"}, {"name": "flash", "state": "WARN"}],
                "images": {"abs": {"family": "C3503", "variant": 0xC000}},
                "native_entry_execution": {"matches_flat": True},
                "shots": [{"stage": "abs-boot", "display_nonblack": 117638}],
            }),
            encoding="utf-8",
        )
        (sim_dir / "abs-uart.log").write_text("boot ok\n", encoding="utf-8")
        (sim_dir / "abs-00-boot-display.png").write_bytes(b"\x89PNG\r\n\x1a\n")

        try:
            attach_alisim(sim_dir, arch, abs_path=a2, seq_override="0004", pointer_path=ptr)
            raise AssertionError("mismatched SHA-256 should fail")
        except ArchiveError:
            pass

        attached = attach_alisim(sim_dir, arch, abs_path=a1, pointer_path=ptr)
        assert attached.name == "0004"
        assert (attached / "alisim-report.json").is_file()
        assert (attached / "alisim-uart.log").is_file()
        assert (attached / "screens" / "abs-00-boot-display.png").is_file()

        idx = (arch / "INDEX.md").read_text(encoding="utf-8")
        assert "firmware_0001.abs" in idx and "firmware_0004.abs" in idx and "**PASS** (2/2, 6/6 keys)" in idx

        # 4. Verify passes on intact archive and catches image & sidecar corruption
        assert verify_archive(arch) == 0
        sc_f3 = f3 / "firmware_0003.abs.json"
        sc_orig = sc_f3.read_text(encoding="utf-8")
        sc_bad = json.loads(sc_orig)
        sc_bad["device"]["irCoding"] = "ext00"
        sc_f3.write_text(json.dumps(sc_bad), encoding="utf-8")
        assert verify_archive(arch) == 1
        sc_f3.write_text(sc_orig, encoding="utf-8")
        assert verify_archive(arch) == 0
        with (f1 / "firmware_0001.abs").open("r+b") as fh:
            fh.seek(0x22000)
            fh.write(b"CORRUPT")
        assert verify_archive(arch) == 1

    print("selftest: PASS (archive numbering, NCRC validation, dedup, AliSimulator attach, verify)")
    return 0


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--archive-dir", type=Path, default=DEFAULT_ARCHIVE_DIR)
    ap.add_argument("--pointer", type=Path, default=DEFAULT_POINTER)
    ap.add_argument("--abs", type=Path, help="4 MiB NCRC .abs image path")
    ap.add_argument("--manifest", type=Path, help="repack manifest JSON from repack_ali_abs.py")
    ap.add_argument("--label", default="", help="optional short note stored in manifest.json and INDEX.md")
    ap.add_argument("--dedup", action="store_true", help="skip creating a new sequence number if SHA-256 matches latest")
    ap.add_argument("--attach-alisim", type=Path, help="attach report.json, abs-uart.log, and display PNGs from this dir")
    ap.add_argument("--seq", help="explicit build number (e.g. 0001) when using --attach-alisim")
    ap.add_argument("--verify", action="store_true", help="verify all archived builds against .sha256 and manifest.json")
    ap.add_argument("--index-only", action="store_true", help="regenerate builds/INDEX.md without copying files")
    ap.add_argument("--selftest", action="store_true", help="run self-tests in a temporary directory")
    args = ap.parse_args(argv)

    try:
        if args.selftest:
            return selftest()
        if args.verify:
            return verify_archive(args.archive_dir)
        if args.index_only:
            p = regenerate_index(args.archive_dir)
            print(f"updated {p}")
            return 0
        if args.attach_alisim is not None:
            attach_alisim(
                args.attach_alisim,
                args.archive_dir,
                abs_path=args.abs,
                seq_override=args.seq,
                pointer_path=args.pointer,
            )
            return 0
        if args.abs is not None:
            archive_build(
                args.abs,
                args.archive_dir,
                manifest_src=args.manifest,
                label=args.label,
                dedup=args.dedup,
                pointer_path=args.pointer,
            )
            return 0
    except ArchiveError as exc:
        print(f"archive error: {exc}", file=sys.stderr)
        return 1

    ap.print_help()
    return 2


if __name__ == "__main__":
    raise SystemExit(main())
