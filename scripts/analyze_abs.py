#!/usr/bin/env python3
"""Analyzer for ALi-family set-top-box flash images (.abs / SPI-NOR dumps).

Reads a 4 MiB image, maps its NCRC container blocks, measures entropy, and can
diff two images sector-by-sector. Written for the Super Golden Lazer H27
investigation (docs/research/super-golden-lazer-h27/); generic enough to reuse
on related ALi M35xx/M36xx boxes.

Usage:
    python3 scripts/analyze_abs.py map   IMAGE.abs
    python3 scripts/analyze_abs.py diff  A.abs B.abs
    python3 scripts/analyze_abs.py json  IMAGE.abs > blockmap.json

Notes
-----
* Block header layout (empirical, from 9 observed blocks): 16 bytes, with the
  ASCII magic "NCRC" at offset 12, followed by 16-byte name, 16-byte version
  and 16-byte date fields.
* Nothing here decrypts firmware: the main application area tests at the
  entropy ceiling and matches no standard container, so it is either
  encrypted or compressed with a vendor-proprietary scheme. This tool reports
  that fact, it does not defeat it.
"""

from __future__ import annotations

import hashlib
import json
import math
import sys
from collections import Counter
from pathlib import Path

MAGIC = b"NCRC"
SECTOR = 64
NAMELEN, VERLEN, DATELEN = 16, 16, 16


def entropy(chunk: bytes) -> float:
    if not chunk:
        return 0.0
    counts = Counter(chunk)
    n = len(chunk)
    return -sum((c / n) * math.log2(c / n) for c in counts.values())


def _field(raw: bytes, start: int, length: int) -> str:
    return raw[start:start + length].split(b"\x00")[0].decode("latin-1", "replace")


def blocks(data: bytes) -> list[dict]:
    """Locate container blocks and describe each one."""
    starts = [i - 12 for i in range(len(data)) if data.startswith(MAGIC, i) and i >= 12]
    out = []
    for n, h in enumerate(starts):
        name = _field(data, h + 16, NAMELEN)
        if not name and n:                     # stray magic inside payload
            continue
        end = starts[n + 1] if n + 1 < len(starts) else len(data)
        out.append({
            "offset": f"0x{h:08x}",
            "extent": f"0x{end - h:#x}",
            "name": name,
            "version": _field(data, h + 32, VERLEN),
            "date": _field(data, h + 48, DATELEN),
            "entropy": round(entropy(data[h:end]), 2),
            "sha256": hashlib.sha256(data[h:end]).hexdigest()[:16],
        })
    return out


def summary(data: bytes) -> dict:
    return {
        "size": len(data),
        "sha256": hashlib.sha256(data).hexdigest(),
        "entropy_whole": round(entropy(data), 2),
        "blocks": blocks(data),
    }


def cmd_map(path: str) -> None:
    data = Path(path).read_bytes()
    info = summary(data)
    print(f"{path}")
    print(f"  size={info['size']} bytes  sha256={info['sha256']}")
    print(f"  whole-image entropy={info['entropy_whole']} bits/byte "
          f"(8.00 = no exploitable structure)")
    print()
    print(f"  {'offset':>10}  {'extent':>10}  {'H':>4}  {'name':<18} "
          f"{'version':<16} {'date':<12} sha256[:16]")
    for b in info["blocks"]:
        print(f"  {b['offset']:>10}  {b['extent']:>10}  {b['entropy']:>4}  "
              f"{b['name']:<18} {b['version']:<16} {b['date']:<12} {b['sha256']}")


def cmd_diff(a: str, b: str) -> None:
    da, db = Path(a).read_bytes(), Path(b).read_bytes()
    if len(da) != len(db):
        print(f"size mismatch: {len(da)} vs {len(db)}", file=sys.stderr)
        sys.exit(2)
    diffs = [i for i in range(0, len(da), SECTOR) if da[i:i + SECTOR] != db[i:i + SECTOR]]
    print(f"A = {a}")
    print(f"B = {b}")
    if not diffs:
        print("identical")
        return
    print(f"differing {SECTOR}-byte sectors: {len(diffs)} / {len(da)//SECTOR} "
          f"({100*len(diffs)/(len(da)//SECTOR):.1f}%)")
    print(f"first at 0x{diffs[0]:06x}, last at 0x{diffs[-1]:06x}")
    # coarse map: 64 KiB windows
    print("\n  64 KiB window map (X = differs):")
    win = 0x10000
    for off in range(0, len(da), win):
        n = sum(1 for d in diffs if off <= d < off + win)
        if n:
            print(f"    {off:#08x}  {'X' * min(48, 1 + n * 48 // (win // SECTOR))}  ({n} sectors)")


def cmd_json(path: str) -> None:
    print(json.dumps(summary(Path(path).read_bytes()), indent=2))


if __name__ == "__main__":
    if len(sys.argv) < 3:
        print(__doc__)
        sys.exit(2)
    cmd = sys.argv[1]
    if cmd == "map":
        cmd_map(sys.argv[2])
    elif cmd == "diff":
        cmd_diff(sys.argv[2], sys.argv[3])
    elif cmd == "json":
        cmd_json(sys.argv[2])
    else:
        print(__doc__)
        sys.exit(2)
