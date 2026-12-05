#!/usr/bin/env python3
"""Print `<name> <hex-value>` for every defined symbol in an ELF32 image.

Used by tools/full_pipeline.sh to check the entry points the box needs, without
requiring binutils on the build machine (the LLVM path ships objcopy, not nm).

    python3 tools/symbols.py build/llvm/ali_m3510c_fw.elf [name ...]
"""
from __future__ import annotations

import struct
import sys
from pathlib import Path

SHT_SYMTAB = 2
SHN_UNDEF = 0


def symbols(path: Path) -> dict[str, int]:
    d = path.read_bytes()
    if d[:4] != b"\x7fELF" or d[4] != 1 or d[5] != 1:
        raise SystemExit(f"{path}: not a 32-bit little-endian ELF")
    shoff = struct.unpack_from("<I", d, 0x20)[0]
    entsz, count, _ = struct.unpack_from("<HHH", d, 0x2E)
    out: dict[str, int] = {}
    for i in range(count):
        base = shoff + i * entsz
        typ = struct.unpack_from("<I", d, base + 4)[0]
        if typ != SHT_SYMTAB:
            continue
        off, size = struct.unpack_from("<II", d, base + 16)
        link = struct.unpack_from("<I", d, base + 24)[0]
        stroff = struct.unpack_from("<I", d, shoff + link * entsz + 16)[0]
        for j in range(size // 16):
            name, value, _sz, _info, _other, shndx = struct.unpack_from(
                "<IIIBBH", d, off + j * 16)
            if shndx == SHN_UNDEF or not name:
                continue
            end = d.find(b"\0", stroff + name)
            out[d[stroff + name:end].decode("latin-1")] = value
    return out


def main(argv: list[str]) -> int:
    if not argv:
        print(__doc__, file=sys.stderr)
        return 2
    syms = symbols(Path(argv[0]))
    wanted = argv[1:]
    for name, value in sorted(syms.items()):
        if not wanted or name in wanted:
            print(f"{name} {value:08x}")
    if wanted:
        missing = [w for w in wanted if w not in syms]
        if missing:
            print("missing: " + " ".join(missing), file=sys.stderr)
            return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
