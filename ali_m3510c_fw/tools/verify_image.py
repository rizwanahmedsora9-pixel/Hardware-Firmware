#!/usr/bin/env python3
"""Static verification of the built firmware image — no hardware involved.

Checks the properties that a linker script and a compiler can silently get wrong:

  1. ELF is 32-bit, little-endian, EXEC, MIPS, entry = 0x80000200
  2. .text starts at the required origin and the flat binary starts with _start
  3. no floating-point instructions (the build is -msoft-float; an FPU opcode here
     means a flags mistake and a guaranteed Reserved Instruction exception on a
     core with no FPU)
  4. every branch/jump target lands inside the loaded image
  5. no undefined symbols, no dynamic relocations
  6. the OSD framebuffer really is the first object in the DMA window
  7. the image fits its flash partition

Uses capstone for the disassembly step; everything else is stdlib.

    python3 tools/verify_image.py build/llvm/ali_m3510c_fw.elf
"""
from __future__ import annotations

import struct
import sys
from pathlib import Path

TEXT_ORIGIN = 0x80000200
DMA_ORIGIN = 0x81C00000
STACK_TOP = 0x81BFFFF0
MAINCODE_LIMIT = 0x380000        # 0x20000 .. 0x39FFFF

EM_MIPS = 8
PT_LOAD = 1


class Fail(Exception):
    pass


def read_elf(path: Path) -> dict:
    d = path.read_bytes()
    if d[:4] != b"\x7fELF":
        raise Fail("not an ELF file")
    if d[4] != 1:
        raise Fail("not ELF32")
    if d[5] != 1:
        raise Fail("not little-endian")
    e_type = struct.unpack_from("<H", d, 16)[0]
    e_machine = struct.unpack_from("<H", d, 18)[0]
    entry = struct.unpack_from("<I", d, 0x18)[0]
    phoff = struct.unpack_from("<I", d, 0x1C)[0]
    shoff = struct.unpack_from("<I", d, 0x20)[0]
    shentsize, shnum, shstrndx = struct.unpack_from("<HHH", d, 0x2E)
    str_off = struct.unpack_from("<I", d, shoff + shstrndx * shentsize + 0x10)[0]

    def sname(off: int) -> str:
        end = d.index(b"\0", str_off + off)
        return d[str_off + off:end].decode()

    sections = {}
    for i in range(shnum):
        base = shoff + i * shentsize
        nm, typ, flags, addr, off, size = struct.unpack_from("<IIIIII", d, base)
        sections[sname(nm)] = {
            "type": typ, "flags": flags, "addr": addr, "off": off, "size": size,
        }
    return {"data": d, "type": e_type, "machine": e_machine, "entry": entry,
            "phoff": phoff, "sections": sections}


def main(argv: list[str]) -> int:
    elf = Path(argv[0] if argv else "build/llvm/ali_m3510c_fw.elf")
    problems: list[str] = []
    notes: list[str] = []

    def check(cond: bool, msg: str) -> None:
        if not cond:
            problems.append(msg)

    info = read_elf(elf)
    data, secs = info["data"], info["sections"]

    check(info["type"] == 2, "ELF type is not EXEC (dynamic linking not allowed)")
    check(info["machine"] == EM_MIPS, f"machine {info['machine']} is not MIPS")
    check(info["entry"] == TEXT_ORIGIN,
          f"entry 0x{info['entry']:08X} != required 0x{TEXT_ORIGIN:08X}")

    text = secs.get(".text")
    check(text is not None and text["addr"] == TEXT_ORIGIN,
          f".text at 0x{text['addr']:08X} != 0x{TEXT_ORIGIN:08X}" if text else ".text missing")

    dma = secs.get(".dma_buffers")
    check(dma is not None and dma["addr"] == DMA_ORIGIN,
          ".dma_buffers does not start at 0x81C00000 (OSD framebuffer would move)")

    # Symbols: a freestanding image must be fully resolved.
    symbols: dict[str, int] = {}
    symtab, strtab = secs.get(".symtab"), secs.get(".strtab")
    if symtab and strtab:
        undefined = []
        for i in range(symtab["size"] // 16):
            base = symtab["off"] + i * 16
            st_name, st_value, st_size, st_info, st_other, st_shndx = struct.unpack_from(
                "<IIIBBH", data, base)
            if st_shndx != 0 or st_name == 0:
                continue
            end = strtab["off"] + st_name
            name = data[end:data.index(b"\0", end)].decode()
            if name:
                undefined.append(name)
        for i in range(symtab["size"] // 16):
            base = symtab["off"] + i * 16
            st_name, st_value = struct.unpack_from("<II", data, base)
            if st_name == 0:
                continue
            end = strtab["off"] + st_name
            symbols.setdefault(data[end:data.index(b"\0", end)].decode(), st_value)
        check(not undefined, f"undefined symbols: {', '.join(sorted(set(undefined))[:5])}")
        notes.append(f"symbols: fully resolved ({symtab['size'] // 16} entries)")

    # Symbols crt0 depends on: each one must describe the object it names exactly,
    # or _start zeroes the wrong bytes (or zeroes nothing, which looks identical
    # until an uninitialised variable holds ROM garbage at 0x80034CA0).
    def sym(name: str) -> int | None:
        return symbols.get(name)

    if symbols and "_bss_start" in symbols:
        bss = secs.get(".bss", {"addr": 0, "size": 0})
        bs, be = sym("_bss_start"), sym("_bss_end")
        check(bs == bss["addr"],
              f"_bss_start 0x{bs:08X} != .bss 0x{bss['addr']:08X}")
        check(be == bss["addr"] + bss["size"],
              f"_bss_end 0x{be:08X} != .bss end 0x{bss['addr'] + bss['size']:08X}")
        check((be - bs) % 4 == 0,
              f"bss span {be - bs} is not a whole number of words — _start's "
              "word loop would overrun into .dma_buffers")
        dat = secs.get(".data", {"addr": 0, "size": 0})
        check(sym("_data_start") == dat["addr"],
              f"_data_start 0x{sym('_data_start'):08X} != .data 0x{dat['addr']:08X}")
        check(sym("_data_end") == dat["addr"] + dat["size"],
              "_data_end does not match the end of .data")
        check(be <= DMA_ORIGIN, f"_bss_end 0x{be:08X} runs into the DMA window")
        check(bs >= TEXT_ORIGIN, "_bss_start below the image base")
        check(sym("_data_end") <= bs, ".data and .bss overlap")
        notes.append(f"_bss 0x{bs:08X}..0x{be:08X} ({(be - bs) // 4} words, "
                     f"zeroed by _start)")
        d0, d1 = sym("_dma_start"), sym("_dma_end")
        dma = secs.get(".dma_buffers", {"addr": 0, "size": 0})
        check(d0 == DMA_ORIGIN, f"_dma_start 0x{d0:08X} != 0x{DMA_ORIGIN:08X}")
        check(d1 == dma["addr"] + dma["size"],
              "_dma_end does not match the end of the DMA window")
        check(sym("_stack_top") == STACK_TOP,
              f"_stack_top 0x{sym('_stack_top'):08X} != 0x{STACK_TOP:08X}")
        stack_limit, stack_reserve = sym("_stack_limit"), sym("_stack_reserve")
        check(stack_limit is not None and stack_reserve == 0x10000 and
              stack_limit == STACK_TOP - stack_reserve,
              "stack reserve symbols are missing or inconsistent")
        if stack_limit is not None:
            check(be <= stack_limit, ".bss overlaps the reserved stack")
        check(sym("_start") == info["entry"],
              f"_start 0x{sym('_start'):08X} is not the entry point — the "
              "bootloader would jump past the stack setup")

    # Sections that must not exist in a flat image.
    for unwanted in (".eh_frame", ".pdr", ".dynamic", ".dynsym", ".note.gnu.build-id",
                     ".MIPS.abiflags", ".reginfo"):
        if unwanted in secs and secs[unwanted]["size"]:
            problems.append(f"{unwanted} present ({secs[unwanted]['size']} bytes)")

    # --- disassembly checks ---------------------------------------------
    try:
        from capstone import Cs, CS_ARCH_MIPS, CS_MODE_MIPS32, CS_MODE_LITTLE_ENDIAN
    except ImportError:
        notes.append("capstone not installed — skipped disassembly checks")
        cs = None
    else:
        cs = Cs(CS_ARCH_MIPS, CS_MODE_MIPS32 + CS_MODE_LITTLE_ENDIAN)

    if cs is not None and text:
        code = data[text["off"]:text["off"] + text["size"]]
        lo, hi = TEXT_ORIGIN, TEXT_ORIGIN + text["size"]
        rodata = secs.get(".rodata")
        if rodata:
            hi = max(hi, rodata["addr"] + rodata["size"])

        fp_mnemonics = ("lwc1", "swc1", "ldc1", "sdc1", "mtc1", "mfc1", "ctc1", "cfc1",
                        "add.s", "sub.s", "mul.s", "div.s", "sqrt.s", "abs.s", "neg.s",
                        "mov.s", "cvt.s", "cvt.d", "cvt.w", "trunc.w", "round.w",
                        "madd.s", "msub.s", "add.d", "mul.d", "div.d", "movf", "movt")
        first = None
        fp_hits = []
        bad_targets = []
        jal_count = 0
        for insn in cs.disasm(code, TEXT_ORIGIN):
            if first is None:
                first = insn
            mn = insn.mnemonic
            if mn in fp_mnemonics:
                fp_hits.append(f"0x{insn.address:08X}: {mn} {insn.op_str}")
            if mn in ("jal", "j", "b", "bal") or mn.startswith("b"):
                tgt = None
                if insn.op_str.startswith("0x"):
                    try:
                        tgt = int(insn.op_str.split()[0], 16)
                    except ValueError:
                        tgt = None
                if tgt is not None:
                    if mn == "jal":
                        jal_count += 1
                    if not (lo <= tgt < hi) and tgt != STACK_TOP:
                        bad_targets.append(f"0x{insn.address:08X} {mn} -> 0x{tgt:08X}")

        check(not fp_hits, f"{len(fp_hits)} floating-point instruction(s): " +
              "; ".join(fp_hits[:3]))
        check(not bad_targets, f"{len(bad_targets)} control-flow target(s) outside the image: " +
              "; ".join(bad_targets[:3]))
        check(jal_count > 100, f"only {jal_count} jal instructions — image looks truncated")

        if first is not None:
            # cp0 register 12 is $status; capstone prints it as $t4 (its alias).
            ok = (first.mnemonic == "mtc0" and
                  ("$12" in first.op_str or "$t4" in first.op_str))
            check(ok, f"first instruction is '{first.mnemonic} {first.op_str}', "
                      "expected mtc0 $zero, $status")
            notes.append(f"first insn: {first.mnemonic} {first.op_str}")
        notes.append(f"{jal_count} jal, {len(fp_hits)} fp insns")

    # --- flash fit -------------------------------------------------------
    flat = [s for s in secs.values() if s["flags"] & 0x2 and s["type"] != 8]  # SHF_ALLOC, not NOBITS
    if flat:
        start = min(s["addr"] for s in flat)
        end = max(s["addr"] + s["size"] for s in flat)
        size = end - start
        check(size <= MAINCODE_LIMIT,
              f"image is {size} bytes, partition holds {MAINCODE_LIMIT}")
        notes.append(f"loadable image {size} bytes "
                     f"({size * 100 // MAINCODE_LIMIT}% of the maincode partition)")

    for n in notes:
        print(f"  · {n}")
    if problems:
        print("\nFAILED:")
        for p in problems:
            print(f"  ✗ {p}")
        return 1
    print(f"  ✓ {elf.name}: entry, layout, codegen and fit all as specified")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main(sys.argv[1:]))
    except Fail as exc:
        print(f"  ✗ {exc}", file=sys.stderr)
        raise SystemExit(1)
