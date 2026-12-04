#!/usr/bin/env python3
"""Static analysis of the ALi H27 bootloader: link address, chip-ID probes, register map.

Companion to scripts/analyze_abs.py. Reproduces §2–§4 of
docs/research/super-golden-lazer-h27/soc-and-memory-map.md.

    python3 scripts/disasm_h27.py <image.abs>            # full report
    python3 scripts/disasm_h27.py <image.abs> --map      # register map only
    python3 scripts/disasm_h27.py <image.abs> --probe    # chip-ID probes only

Requires: capstone  (pip install capstone)
Not a decryption tool: it reads the *plaintext bootloader* only.
"""

from __future__ import annotations

import collections
import sys
from pathlib import Path

try:
    import capstone
except ImportError:  # pragma: no cover
    sys.exit("pip install capstone first")

BOOT_START, BOOT_END = 0x40, 0x1FE00      # verified extent of the bootloader block
ALI_SOC_BASE = 0xB8000000
KNOWN_CHIP_IDS = {0x3505: "M3505", 0x3503: "M3503", 0x3603: "M3602F/M3606/M3701E",
                  0x3701: "M3701", 0x3821: "M3821", 0x3901: "M3901", 0x3921: "M3921"}


def words(buf: bytes) -> list[int]:
    return [int.from_bytes(buf[i:i + 4], "little") for i in range(0, len(buf) - 3, 4)]


def find_link_base(buf: bytes) -> tuple[int, int, int]:
    """Return (link_low28+alias, hits, total) by maximising call targets inside the image.

    MIPS j/jal encodes only 26 bits; the top nibble comes from the PC. For this image the
    winning base resolves to 0x81000000 (KSEG0 alias of physical 0x01000000).
    """
    w = words(buf)
    targets = [(w[i] & 0x03FFFFFF) << 2 for i in range(len(w)) if (w[i] >> 26) in (2, 3)]
    best = (0, -1)
    for low in range(0, 0x10000000, 0x10000):
        inside = sum(1 for t in targets if BOOT_START <= ((t - low) & 0x0FFFFFFF) < BOOT_END)
        if inside > best[1]:
            best = (low, inside)
    base = 0x80000000 | best[0]
    return base, best[1], len(targets)


def chip_probes(buf: bytes) -> list[tuple[int, int]]:
    """Chip-ID immediates compared near a read of 0xB8000000 (window scan, robust to idiom)."""
    w = words(buf)
    out: list[tuple[int, int]] = []
    for i, x in enumerate(w):
        if (x >> 26) != 0x09 or ((x >> 21) & 31) != 0:      # addiu $t, $zero, imm
            continue
        imm = x & 0xFFFF
        if imm not in KNOWN_CHIP_IDS:
            continue
        lo, hi = max(0, i - 12), min(len(w), i + 12)
        if any((w[k] >> 26) == 0x0F and ((w[k] & 0xFFFF) << 16) == ALI_SOC_BASE
               for k in range(lo, hi)):
            out.append((BOOT_START + i * 4, imm))
    return out


def register_map(buf: bytes) -> collections.Counter:
    w = words(buf)
    hits: collections.Counter = collections.Counter()
    for i in range(len(w) - 3):
        if (w[i] >> 26) == 0x0F and ((w[i] & 0xFFFF) << 16) == ALI_SOC_BASE:
            base = (w[i] >> 16) & 31
            for k in range(1, 4):
                x = w[i + k]
                if (x >> 26) == 0x0D and ((x >> 21) & 31) == base and ((x >> 16) & 31) == base:
                    hits[x & 0xFFFF] += 1
                    break
    return hits


def main(argv: list[str]) -> int:
    if not argv:
        print(__doc__)
        return 2
    data = Path(argv[0]).read_bytes()
    boot = data[BOOT_START:BOOT_END]
    want = argv[1] if len(argv) > 1 else "--all"
    md = capstone.Cs(capstone.CS_ARCH_MIPS,
                     capstone.CS_MODE_MIPS32 | capstone.CS_MODE_LITTLE_ENDIAN)

    base, hits, total = find_link_base(boot)
    if want in ("--all", "--link"):
        print(f"architecture : MIPS32 little-endian (decode test)")
        print(f"link base    : 0x{base:08x}  ({hits}/{total} call targets land in the image, "
              f"{100 * hits / total:.1f} %)")
        prologues = sum(1 for x in words(boot) if (x >> 26) == 0x09 and ((x >> 21) & 31) == 29)
        returns = sum(1 for x in words(boot) if x == 0x03E00008)
        print(f"sanity       : {prologues} stack prologues, {returns} 'jr $ra' returns\n")

    probes = chip_probes(boot)
    if want in ("--all", "--probe"):
        print("chip-ID probes (read 0xB8000000, >>16, compare):")
        for off, imm in probes:
            name = KNOWN_CHIP_IDS.get(imm, "unknown")
            print(f"  file 0x{off:06x}  runtime 0x{base + off:08x}  -> ID 0x{imm:04X}  ({name})")
        print(f"  distinct IDs: {sorted({hex(i) for _, i in probes})}\n")
        if probes:
            off = max(0, probes[0][0] - 24 - BOOT_START)
            print("disassembly around the first probe:")
            for insn in md.disasm(boot[off:off + 44], base + off + BOOT_START):
                print(f"  {insn.address:#010x}: {insn.mnemonic:8} {insn.op_str}")
            print()

    if want in ("--all", "--map"):
        print("peripheral register map (0xB8xxxxxx):")
        for off, count in sorted(register_map(boot).items()):
            print(f"  0xB8{off:06X}  x{count}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
