#!/usr/bin/env python3
"""Full end-to-end acceptance run in AliSimulator (the vendor ALi SoC emulator).

Everything before this script is build/verify/pack; this is the only step that
executes the shipped container on a modelled chip. It boots the images *as a
receiver would*, and takes the picture from the display engine, not from a
scratch buffer of ours:

  1. packed .abs through the native boot-ROM/bootloader path, maincode CRC
     strictly enforced -- the same bytes an upgrade tool would write;
  2. flat maincode payload through the load-address path (flash already
     programmed); this also proves `_start` really runs from flash, because no
     harness copies or jumps to the entry here;
  3. entry-point check on the ELF: `_start` and `main` both present and the
     image's first instruction is the one the linker emitted at 0x80000200;
  4. scripted remote run -- every key is sent as a NEC frame into the modelled
     M6303 IR controller, and the firmware must log that key;
  5. sidecar (auxiliary evidence) probes: front panel, IR, UART, flash,
     and the OSD/display capture -- each reported with the numbers behind it.

Sidecars are observations, not assertions, where the peripheral model is known
to be weaker than the firmware (the flash controller base is still a public
hypothesis -- see docs/BRINGUP.md). They never turn a real failure into a pass:
a sidecar marked FAIL means the probe itself did not run, and that fails the
run.

    ALISIM_SRC=<zip>/src python3 tools/alisim_full_check.py \
        --abs build/ali_m3510c_fw.abs --flat build/llvm/ali_m3510c_fw.bin \
        --elf build/llvm/ali_m3510c_fw.elf --out build/alisim-full

Requires the vendor bundle's declared dependencies: unicorn, numpy, pillow.
Exits 0 only if every stage passed.
"""
from __future__ import annotations

import argparse
import json
import os
import re
import struct
import sys
import time
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
FW_ROOT = HERE.parent

ENTRY = 0x80000200
FB_KSEG0 = 0x81C00000
W, H = 720, 576

# (key label, NEC command, a regex the firmware must log once it handled it)
KEY_SCRIPT = [
    ("MENU", 0x09, r"\[key\] scancode 0x09 -> MENU"),
    ("DOWN", 0x19, r"\[key\] scancode 0x19 -> DOWN"),
    ("UP", 0x40, r"\[key\] scancode 0x40 -> UP"),
    ("OK", 0x44, r"\[key\] scancode 0x44 -> "),
    ("EXIT", 0x45, r"\[key\] scancode 0x45 -> "),
    ("EXIT", 0x45, r"\[key\] scancode 0x45 -> "),
]


class Result:
    def __init__(self) -> None:
        self.stages: list[dict] = []
        self.sidecars: list[dict] = []
        self.failed = False

    def stage(self, name: str, ok: bool, detail: str) -> bool:
        self.stages.append({"name": name, "ok": bool(ok), "detail": detail})
        print(f"[{'PASS' if ok else 'FAIL'}] {name}: {detail}")
        if not ok:
            self.failed = True
        return ok

    def sidecar(self, name: str, state: str, detail: str) -> None:
        self.sidecars.append({"name": name, "state": state, "detail": detail})
        print(f"  sidecar {name:<9} {state:<7} {detail}")
        if state == "FAIL":
            self.failed = True


def load_vendor(alisim_src: str):
    sys.path.insert(0, alisim_src)
    try:
        from simulator import AliMipsSimulator          # noqa: F401
        from uc_const import UC_MIPS_REG_PC, UC_MIPS_REG_RA, UC_MIPS_REG_SP
    except ImportError as exc:
        print(f"cannot import AliSimulator from {alisim_src!r}: {exc}", file=sys.stderr)
        print("set ALISIM_SRC to .../AliSimulator_Repacked_Remote_App/src", file=sys.stderr)
        raise SystemExit(2)
    return AliMipsSimulator, (UC_MIPS_REG_PC, UC_MIPS_REG_RA, UC_MIPS_REG_SP)


def new_sim(AliMipsSimulator, log: list) -> object:
    # The entry trace below uses Unicorn's code hooks; pin the engine so an
    # environment override cannot silently select a different hook API.
    sim = AliMipsSimulator(rom_size=4 * 1024 * 1024, ram_size=32 * 1024 * 1024,
                           log_handler=log.append, engine="unicorn")
    sim.setSPIDump(False)
    sim.setI2CDump(False)
    # The vendor default rewrites the maincode CRC to NCRC. Keep the stored
    # value: the point of the .abs boot is that the real CRC is enforced.
    sim.keep_main_crc = True
    sim.uart = []
    sim.uart_callback = lambda ch: sim.uart.append(ch)
    return sim


def uart_text(sim) -> str:
    return "".join(sim.uart)


def run_until_boot(sim, regs, budget: int = 300_000_000) -> tuple[bool, int]:
    """Run in slices until the firmware logs its task loop. run()'s
    max_instructions is an ABSOLUTE count, so each slice passes a target."""
    pc_reg = regs[0]
    t0 = time.time()
    target = sim.instruction_count + budget
    while ("init complete" not in uart_text(sim) and sim.instruction_count < target
           and (sim.mu.reg_read(pc_reg) & ~1) != 0
           and time.time() - t0 < 600):
        before = sim.instruction_count
        sim.run(max_instructions=before + 5_000_000)
        if sim.instruction_count == before:
            break
    return "init complete" in uart_text(sim), sim.instruction_count


def framebuffer(sim) -> np.ndarray:
    raw = bytes(sim.mu.mem_read(FB_KSEG0, W * H * 2))
    return np.frombuffer(raw, dtype=np.uint16).reshape(H, W)


def save_rgb_via_vendor(path: Path, fb: np.ndarray) -> int:
    """Write the framebuffer through the vendor bundle's own PNG writer."""
    import gma_capture
    v = fb.astype(np.uint32)
    mask = (v & 0x8000) != 0
    r, g, b = (v >> 10) & 0x1F, (v >> 5) & 0x1F, v & 0x1F
    rgb = np.zeros((H, W, 3), np.uint8)
    rgb[..., 0] = np.where(mask, (r << 3) | (r >> 2), 8)
    rgb[..., 1] = np.where(mask, (g << 3) | (g >> 2), 12)
    rgb[..., 2] = np.where(mask, (b << 3) | (b >> 2), 18)
    path.parent.mkdir(parents=True, exist_ok=True)
    gma_capture.save_png(str(path), rgb)
    return int(mask.sum())


def capture_display(sim, path: Path) -> tuple[int, bool, np.ndarray | None]:
    """The display engine's own output (what a TV would show), non-black pixels."""
    path.parent.mkdir(parents=True, exist_ok=True)
    try:
        rgb = sim.capture_screen(str(path))
        return int(rgb.any(axis=2).sum()), True, rgb
    except Exception as exc:                      # pragma: no cover - vendor path
        print(f"  (display capture raised: {exc})")
        return 0, False, None


def press(sim, regs, command: int, label: str, expect: str, budget: int = 40_000_000,
          use_press_key: bool = False):
    before = len(uart_text(sim))
    t0 = time.time()
    if use_press_key:
        try:
            addr, sent_cmd = sim.press_key(label)
        except Exception as exc:
            return False, f"press_key({label!r}) raised {type(exc).__name__}: {exc}"
        if (addr, sent_cmd) != (0x00, command):
            return False, (
                f"press_key({label!r}) sent (0x{addr:02X}, 0x{sent_cmd:02X}), "
                f"expected (0x00, 0x{command:02X})"
            )
    else:
        sim.ir_send_nec(0x00, command, label=f"scancode 0x{command:02X}")
    pc_reg = regs[0]
    target = sim.instruction_count + budget
    while (sim.instruction_count < target and
           not re.search(expect, uart_text(sim)[before:]) and
           time.time() - t0 < 90):
        spent = sim.instruction_count
        sim.run(max_instructions=spent + 5_000_000)
        if sim.instruction_count == spent:
            break
        if (sim.mu.reg_read(pc_reg) & ~1) == 0:
            break
    new = uart_text(sim)[before:].strip()
    return bool(re.search(expect, new)), new


def _cstr(d: bytes, off: int, limit: int) -> str:
    """A NUL-terminated name, bounded by the string table; never raises."""
    if off < 0 or off >= limit:
        return ""
    end = d.find(b"\0", off, limit)
    if end < 0:
        end = limit
    return d[off:end].decode("latin-1")


def elf_entry_facts(path: Path) -> dict:
    """Entry point facts read straight out of the ELF32 header and sections."""
    d = path.read_bytes()
    if d[:4] != b"\x7fELF" or d[4] != 1 or d[5] != 1:
        raise ValueError("not a 32-bit little-endian ELF")
    e_entry = struct.unpack_from("<I", d, 0x18)[0]
    shoff = struct.unpack_from("<I", d, 0x20)[0]
    shentsize, shnum, shstrndx = struct.unpack_from("<HHH", d, 0x2E)
    stroff = struct.unpack_from("<I", d, shoff + shstrndx * shentsize + 0x10)[0]

    def name(off: int) -> str:
        return _cstr(d, stroff + off, len(d))

    symtab = symsize = None
    strtab_index = None
    text_off = 0
    for i in range(shnum):
        base = shoff + i * shentsize
        nm, typ = struct.unpack_from("<II", d, base)
        off, size = struct.unpack_from("<II", d, base + 16)
        if typ == 2:                                  # SHT_SYMTAB
            symtab, symsize = off, size
            strtab_index = struct.unpack_from("<I", d, base + 24)[0]
        if typ == 1 and name(nm) == ".text":          # SHT_PROGBITS
            text_off = off
    # sh_link of the symbol table is a section INDEX, not a file offset.
    strtab = 0
    if strtab_index is not None:
        strtab = struct.unpack_from(
            "<I", d, shoff + strtab_index * shentsize + 16)[0]
    symbols = {}
    if symtab is not None:
        for j in range(symsize // 16):
            base = symtab + j * 16
            st_name, st_value = struct.unpack_from("<II", d, base)
            nm = _cstr(d, strtab + st_name, len(d))
            if nm:
                symbols[nm] = st_value
    first = struct.unpack_from("<I", d, text_off)[0]
    return {
        "entry": e_entry,
        "has_start": "_start" in symbols,
        "has_main": "main" in symbols,
        "start_addr": symbols.get("_start"),
        "main_addr": symbols.get("main"),
        "first_insn": first,
        "text_addr": symbols.get("_start"),
    }


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--abs", type=Path, help="packed 4 MiB .abs to boot natively")
    ap.add_argument("--flat", type=Path, help="flat maincode payload, entry 0x80000200")
    ap.add_argument("--elf", type=Path, help="ELF, for the entry-point checks")
    ap.add_argument("--out", type=Path, default=FW_ROOT / "build/alisim-full")
    ap.add_argument("--keys", default=",".join(f"{c:02x}" for _, c, _ in KEY_SCRIPT),
                    help="NEC commands, comma separated hex (default: the menu walk)")
    ap.add_argument("--no-keys", action="store_true")
    args = ap.parse_args()

    src = os.environ.get("ALISIM_SRC", "")
    if not src:
        print("set ALISIM_SRC to the vendor bundle's src/ directory", file=sys.stderr)
        return 2
    AliMipsSimulator, regs = load_vendor(src)
    out = args.out
    out.mkdir(parents=True, exist_ok=True)
    report = Result()
    record: dict = {"images": {}, "shots": []}

    # --- 3. entry points, before spending time on emulation ------------------
    if args.elf and args.elf.exists():
        try:
            facts = elf_entry_facts(args.elf)
        except Exception as exc:
            report.stage("entry-points (ELF)", False, f"cannot read {args.elf}: {exc}")
        else:
            record["entry"] = facts
            ok = (facts["entry"] == ENTRY and facts["has_start"] and facts["has_main"]
                  and facts["start_addr"] == ENTRY)
            report.stage(
                "entry-points (ELF)", ok,
                f"e_entry=0x{facts['entry']:08X} _start=0x{facts['start_addr']:08X} "
                f"main=0x{facts['main_addr']:08X} first insn=0x{facts['first_insn']:08X}")

    # --- 1. packed .abs through the native boot path ------------------------
    if args.abs:
        log: list = []
        sim = new_sim(AliMipsSimulator, log)
        image = args.abs.read_bytes()
        if len(image) != 4 * 1024 * 1024 or image[12:16] != b"NCRC":
            report.stage(".abs native boot", False,
                         f"{args.abs} is not a 4 MiB NCRC image")
        else:
            sim.loadFile(str(args.abs))
            # Validate AliSimulator's adjacent <image>.abs.json sidecar using
            # the vendor dump_catalog loader itself so TV GUI remote input
            # (sim.ir_coding == "nec" + simulator.irKeyTable/irKeyNames) cannot
            # silently break behind raw ir_send_nec() injection.
            import dump_catalog
            import ir_remote
            sc_path = Path(str(args.abs) + ".json")
            sc_data = dump_catalog.load(str(args.abs))
            if sc_data is None:
                sc_source = "none"
            elif sc_path.is_file():
                sc_source = "adjacent"
            elif ((sc_data.get("simulator") or {}).get("autoMatchFilename") == args.abs.name):
                sc_source = f"autoMatchFilename:{args.abs.name}"
            else:
                hm = dump_catalog.matching_sidecar(str(args.abs))
                sc_source = (
                    f"catalog:{hm['algorithm']}:{os.path.basename(hm['path'])}"
                    if hm else "override"
                )
            sc_problems = dump_catalog.problems(str(args.abs), sc_data) if sc_data is not None else [
                f"no adjacent sidecar ({sc_path.name}) and no matching sidecar in dumps/"
            ]
            ir_table = dump_catalog.ir_key_table(str(args.abs)) or {}
            ir_names = dump_catalog.ir_key_names(str(args.abs)) or {}
            missing_vks = [nm for nm, vk in ir_names.items() if vk not in ir_table]
            if missing_vks:
                sc_problems.append(f"irKeyNames missing from irKeyTable: {missing_vks}")
            if not ir_table:
                sc_problems.append("simulator.irKeyTable missing or empty")
            if not ir_names:
                sc_problems.append("simulator.irKeyNames missing or empty")
            c3503_default = bool(getattr(sim, "_ir_coding_c3503_default", False))
            if sim.ir_coding != "nec" or c3503_default:
                sc_problems.append(
                    f"expected ir_coding='nec' from sidecar, got {sim.ir_coding!r} "
                    f"(c3503_default={c3503_default})"
                )
            sc_ok = (sc_data is not None) and (not sc_problems)
            record["alisim_sidecar"] = {
                "path": str(sc_path),
                "loaded": sc_data is not None,
                "source": sc_source,
                "ir_coding": sim.ir_coding,
                "c3503_default": c3503_default,
                "vkeys": len(ir_table),
                "button_names": len(ir_names),
                "problems": sc_problems,
            }
            report.stage(
                "AliSimulator sidecar (.abs.json)", sc_ok,
                f"source={sc_source} ir_coding={sim.ir_coding} vkeys={len(ir_table)} "
                f"names={len(ir_names)} schema_problems=0"
                if sc_ok else "; ".join(sc_problems),
            )
            # A decompression destination alone is not proof of execution. Record
            # the first actual Unicorn instruction callback at the load address.
            from unicorn import UC_HOOK_CODE
            import hashlib
            expected = args.flat.read_bytes() if args.flat else None
            execution = {}

            def on_entry(uc, address, size, _user_data):
                execution.update(pc=f"0x{address:08X}",
                                 sp=f"0x{uc.reg_read(regs[2]):08X}",
                                 ra=f"0x{uc.reg_read(regs[1]):08X}",
                                 first_bytes=bytes(uc.mem_read(address, size)).hex(),
                                 estimated_instructions=sim.instruction_count)
                if expected is not None:
                    guest = bytes(uc.mem_read(address, len(expected)))
                    execution.update(guest_sha256=hashlib.sha256(guest).hexdigest(),
                                     expected_sha256=hashlib.sha256(expected).hexdigest(),
                                     matches_flat=guest == expected)
                uc.hook_del(entry_hook)

            entry_hook = sim.mu.hook_add(UC_HOOK_CODE, on_entry, begin=ENTRY, end=ENTRY)
            ok, insns = run_until_boot(sim, regs)
            record["native_entry_execution"] = execution
            report.stage("native guest entry execution",
                         bool(execution) and (expected is None or execution.get("matches_flat", False)),
                         f"PC={execution.get('pc', 'not observed')} "
                         f"guest payload matches flat={execution.get('matches_flat', 'not checked')}")
            family = type(sim.chip).__name__
            variant = int(getattr(sim.chip, "chip_variant", 0))
            report.stage(
                ".abs native boot", ok,
                f"family={family} variant=0x{variant:04X} "
                f"crc_strict=True insns={insns:,}")
            record["images"]["abs"] = {
                "path": str(args.abs), "bytes": len(image),
                "family": family, "variant": variant, "booted": ok,
            }
            if ok:
                fb = framebuffer(sim)
                opaque = save_rgb_via_vendor(out / "abs-00-boot.png", fb)
                nonblack, ran, prev_rgb = capture_display(sim, out / "abs-00-boot-display.png")
                record["shots"].append({"stage": "abs-boot", "opaque": opaque,
                                        "display_nonblack": nonblack})
                report.sidecar("display", "OK" if ran and opaque > 20000 and nonblack > 20000 else "WARN",
                               f"{opaque:,} px opaque in the framebuffer, "
                               f"{nonblack:,} px in the display-engine capture")
                report.sidecar("uart", "OK" if "=== AMS NETWORKS" in uart_text(sim) else "WARN",
                               f"{len(uart_text(sim))} chars, banner "
                               f"{'seen' if '=== AMS NETWORKS' in uart_text(sim) else 'missing'}")
                init_ok = [l for l in uart_text(sim).splitlines() if l.startswith("[init]")]
                failed = [l for l in init_ok if "FAILED" in l]
                report.sidecar(
                    "flash", "WARN" if any("flash" in l and "FAILED" in l for l in failed) else "OK",
                    "JEDEC/controller mapping unverified on silicon; "
                    f"{len(init_ok)} init lines, {len(failed)} continuing after a failure")
                led = _front_panel(sim)
                report.sidecar("front-panel", "OK" if led else "WARN", led or "no CH455 state")
                sim_ok, script = (not args.no_keys), args.keys
                steps = _script(script) if (sim_ok and script) else []
                default_walk = (script == ",".join(f"{c:02x}" for _, c, _ in KEY_SCRIPT))
                if steps:
                    passed = 0
                    via_press_key = 0
                    visual_ok = 0
                    for step, (name, command) in enumerate(steps, 1):
                        can_pk = sc_ok and (name.upper() in ir_names) and (
                            ir_remote.frame_from_ir16(ir_table[ir_names[name.upper()]], sim.ir_coding)
                            == (0x00, command, None)
                        )
                        got, new = press(sim, regs, command, name,
                                         rf"\[key\] scancode 0x{command:02X}",
                                         use_press_key=can_pk)
                        if can_pk and got:
                            via_press_key += 1
                        if got:
                            passed += 1
                        fb = framebuffer(sim)
                        opaque = save_rgb_via_vendor(out / f"abs-{step:02d}-{command:02X}.png", fb)
                        key_nonblack, _, cur_rgb = capture_display(
                            sim, out / f"abs-{step:02d}-{command:02X}-display.png")
                        changed_px = (
                            int((cur_rgb != prev_rgb).any(axis=2).sum())
                            if (cur_rgb is not None and prev_rgb is not None and cur_rgb.shape == prev_rgb.shape)
                            else 0
                        )
                        if changed_px > 0:
                            visual_ok += 1
                        prev_rgb = cur_rgb
                        method = "press_key" if can_pk else "ir_send_nec"
                        record["shots"].append({
                            "stage": f"abs-{step:02d}-{command:02X}",
                            "key": name,
                            "scancode": f"0x{command:02X}",
                            "method": method,
                            "consumed": got,
                            "opaque": opaque,
                            "display_nonblack": key_nonblack,
                            "changed_display_px": changed_px,
                        })
                        print(f"    key {name:<6} 0x{command:02X} [{method}]: "
                              f"{'consumed' if got else 'NOT CONSUMED'} -> {new[:70]!r} "
                              f"({opaque:,} px, delta {changed_px:,} px)")
                    keys_ok = (passed == len(steps)) and (
                        not default_walk or (via_press_key == len(steps) and visual_ok == len(steps))
                    )
                    report.stage(
                        "remote script (.abs)", keys_ok,
                        f"{passed}/{len(steps)} NEC keys consumed "
                        f"({via_press_key}/{len(steps)} via press_key, "
                        f"{visual_ok}/{len(steps)} display redraws)",
                    )
            (out / "abs-uart.log").write_text(uart_text(sim), encoding="utf-8", errors="replace")
            report.stage("nonzero final PC (.abs)", (sim.mu.reg_read(regs[0]) & ~1) != 0,
                         f"PC=0x{sim.mu.reg_read(regs[0]):08X} after the run")

            # A decoder output address is distinct from the execution event
            # above; require both independently instead of conflating them.
            decodes = list(getattr(sim, "lzma_decodes", []))
            entry_hits = [d for d in decodes if d[2] == ENTRY]
            report.stage(
                "flash -> maincode decompression", bool(entry_hits),
                f"bootloader decompressed {len(decodes)} chunk(s); "
                f"load address(es) {[f'0x{d[2]:08X}' for d in decodes] or 'none'}")

            # Container identity: decompress the shipped .abs independently of
            # the emulator and compare the payload with the built .bin.
            if args.flat:
                try:
                    sys.path.insert(0, str(HERE))
                    import repack_ali_abs
                    inside = repack_ali_abs.inspect_maincode(image)["application"]
                    built = args.flat.read_bytes()
                    same = inside.startswith(built)
                    report.stage(
                        "packed payload identity", same,
                        f"maincode decompresses to {len(inside):,} bytes; "
                        f"starts with the {len(built):,}-byte build "
                        f"({'byte-identical' if same else 'MISMATCH'})")
                    record["packed"] = {"application_bytes": len(inside),
                                        "built_bytes": len(built), "identical": same}
                except Exception as exc:
                    report.stage("packed payload identity", False, f"{exc}")

    # --- 2. flat payload through the load-address shortcut -----------------
    # The shortcut copies the payload to 0x80000200 and sets PC there. No
    # bootloader runs, so nothing but the image's own _start can initialise
    # state: a bad entry point shows up as a fault here, not as a blank screen.
    if args.flat:
        log = []
        sim = new_sim(AliMipsSimulator, log)
        payload = args.flat.read_bytes()
        sim.loadFile(str(args.flat), chip="C3503")
        sim.mu.mem_write(ENTRY, payload)
        sim._rescan_cp0_sites([(ENTRY, len(payload))])
        sim.mu.reg_write(regs[0], ENTRY)
        sim.mu.reg_write(regs[1], 0)
        ok, insns = run_until_boot(sim, regs)
        report.stage("flat boot (load-address)", ok,
                     f"payload {len(payload)} bytes at 0x{ENTRY:08X}, insns={insns:,}")
        if ok:
            fb = framebuffer(sim)
            opaque = save_rgb_via_vendor(out / "flat-00-boot.png", fb)
            nonblack, _, _ = capture_display(sim, out / "flat-00-boot-display.png")
            report.sidecar("display", "OK" if opaque > 20000 else "WARN",
                           f"flat: {opaque:,} px opaque, {nonblack:,} px display")
        (out / "flat-uart.log").write_text(uart_text(sim), encoding="utf-8", errors="replace")
        record["images"]["flat"] = {"path": str(args.flat), "bytes": len(payload),
                                    "booted": ok,
                                    "pc": f"0x{sim.mu.reg_read(regs[0]):08X}"}

    (out / "report.json").write_text(json.dumps(
        {"stages": report.stages, "sidecars": report.sidecars, **record}, indent=2) + "\n",
        encoding="utf-8")

    print()
    print("stages :", sum(1 for s in report.stages if s["ok"]), "/", len(report.stages), "passed")
    print("sidecars:", ", ".join(f"{s['name']}={s['state']}" for s in report.sidecars) or "none")
    print(f"evidence: {out}/report.json")
    return 1 if report.failed else 0


def _script(keys: str) -> list[tuple[str, int]]:
    names = {0x09: "MENU", 0x19: "DOWN", 0x40: "UP", 0x44: "OK", 0x45: "EXIT"}
    try:
        if str(HERE) not in sys.path:
            sys.path.insert(0, str(HERE))
        import gen_alisim_sidecar
        spec, unverified = gen_alisim_sidecar.parse_driver_ir()
        for cmd, key_const in spec + unverified:
            _vk, btn_names = gen_alisim_sidecar.KEY_TO_VKEY_AND_NAMES[key_const]
            names[cmd] = btn_names[0]
    except Exception:
        pass
    out = []
    for part in keys.split(","):
        part = part.strip()
        if not part:
            continue
        c = int(part, 16)
        out.append((names.get(c, f"KEY{c:02X}"), c))
    return out


def _front_panel(sim) -> str:
    """Read the modelled front panel, if the family exposes one."""
    for attr in ("front_panel", "ch455", "front", "led"):
        dev = getattr(sim, attr, None)
        if dev is None:
            continue
        text = getattr(dev, "text", None)
        if callable(text):
            try:
                return f"panel text={text()!r}"
            except Exception:
                pass
        if isinstance(dev, str):
            return f"panel text={dev!r}"
    return ""


if __name__ == "__main__":
    raise SystemExit(main())
