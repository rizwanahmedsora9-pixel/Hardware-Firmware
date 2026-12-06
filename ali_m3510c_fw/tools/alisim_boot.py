"""Run this firmware in AliSimulator and drive its actual IR/OSD path.

Flat raw image (load-address shortcut):
    ALISIM_SRC=/path/to/AliSimulator_Repacked_Remote_App/src \
      python3 tools/alisim_boot.py build/llvm/ali_m3510c_fw.bin shots 09,19

Packed 4 MiB .abs (native boot-ROM and bootloader path):
    ALISIM_SRC=/path/to/AliSimulator_Repacked_Remote_App/src \
      python3 tools/alisim_boot.py build/ali_m3510c_fw.abs shots 09,19

For `.abs`, no code is copied into RAM by this harness: AliSimulator runs the
bootloader in the supplied dump. Maincode CRC checking is kept enabled. Both
paths use AliSimulator's CPU/device models; no second simulator is involved.

Keys are hex NEC command/scancodes (e.g. 09 = MENU, 19 = DOWN). The harness
saves the raw 720x576 framebuffer and AliSimulator's normal GMA/TV capture for
each stage, so framebuffer output is not mistaken for visible GMA output.
"""
import os
import sys
import time

import numpy as np

_fw_root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
_cached_src = os.path.join(_fw_root, "build", ".alisim",
                           "AliSimulator_Repacked_Remote_App", "src")
_default_src = _cached_src if os.path.isfile(os.path.join(_cached_src, "simulator.py")) else "AliSimulator_Repacked_Remote_App/src"
sys.path.insert(0, os.environ.get("ALISIM_SRC") or _default_src)
from simulator import AliMipsSimulator
from uc_const import UC_MIPS_REG_PC, UC_MIPS_REG_RA

IMG = sys.argv[1]
SHOTS = sys.argv[2] if len(sys.argv) > 2 else "/tmp/alisim_run/shots"
KEYS = sys.argv[3].split(",") if len(sys.argv) > 3 and sys.argv[3] else []
os.makedirs(SHOTS, exist_ok=True)

image = open(IMG, "rb").read()
is_abs = len(image) == 4 * 1024 * 1024 and image[12:16] == b"NCRC"
log, uart = [], []
sim = AliMipsSimulator(rom_size=4 * 1024 * 1024, ram_size=32 * 1024 * 1024,
                       log_handler=log.append)
sim.setSPIDump(False)
sim.setI2CDump(False)
# C3505/C3503's default simulator setup rewrites the maincode CRC to NCRC.
# Keep the stored value intact: repack verification must exercise the real CRC.
sim.keep_main_crc = True
if is_abs:
    sim.loadFile(IMG)  # Auto-detect family and run the actual boot path.
else:
    sim.loadFile(IMG, chip="C3503")
    entry = 0x80000200
    sim.mu.mem_write(entry, image)
    sim._rescan_cp0_sites([(entry, len(image))])
    sim.mu.reg_write(UC_MIPS_REG_PC, entry)
    sim.mu.reg_write(UC_MIPS_REG_RA, 0)
sim.uart_callback = lambda ch: uart.append(ch)


def text():
    return "".join(uart)


def run_for(count):
    target = sim.instruction_count + count
    while sim.instruction_count < target:
        before = sim.instruction_count
        sim.run(max_instructions=min(target, before + 5_000_000))
        if (sim.mu.reg_read(UC_MIPS_REG_PC) & ~1) == 0 or sim.instruction_count == before:
            break


def shot(name):
    fb = np.frombuffer(bytes(sim.mu.mem_read(0x81C00000, 720 * 576 * 2)),
                       dtype=np.uint16).reshape(576, 720)
    v = fb.astype(np.uint32)
    mask = (v & 0x8000) != 0
    rgb = np.zeros((576, 720, 3), np.uint8)
    r, g, b = (v >> 10) & 0x1F, (v >> 5) & 0x1F, v & 0x1F
    rgb[..., 0] = np.where(mask, (r << 3) | (r >> 2), 8)
    rgb[..., 1] = np.where(mask, (g << 3) | (g >> 2), 12)
    rgb[..., 2] = np.where(mask, (b << 3) | (b >> 2), 18)
    path = os.path.join(SHOTS, name)
    import gma_capture
    gma_capture.save_png(path, rgb)
    gma_path = os.path.join(SHOTS, name[:-4] + "-gma.png" if name.endswith(".png") else name + "-gma.png")
    gma_rgb = sim.capture_screen(gma_path)
    print(f"  framebuffer {name}: {int(mask.sum())} opaque px")
    print(f"  AliSimulator GMA {os.path.basename(gma_path)}: {int(gma_rgb.any(axis=2).sum())} nonblack px")
    return path


t0 = time.time()
while (sim.instruction_count < 300_000_000 and "init complete" not in text()
       and (sim.mu.reg_read(UC_MIPS_REG_PC) & ~1) != 0):
    before = sim.instruction_count
    run_for(5_000_000)
    if sim.instruction_count == before:
        break
booted = "init complete" in text()
print(f"boot: {booted}  {sim.instruction_count:,} insns, {time.time() - t0:.1f}s")
print(f"  family={type(sim.chip).__name__} variant=0x{sim.chip.chip_variant:04X} "
      f"PC=0x{sim.mu.reg_read(UC_MIPS_REG_PC):08X} crc_strict={is_abs}")
shot("00-boot.png")
if not booted:
    print("---- UART ----")
    print(text())
    raise SystemExit(3)

for index, key in enumerate(KEYS, 1):
    before = len(text())
    command = int(key, 16) if all(c in "0123456789abcdefABCDEF" for c in key) else None
    try:
        if command is None:
            sent = sim.press_key(key)
        else:
            sim.ir_send_nec(0x00, command, label=f"scancode 0x{command:02X}")
            sent = (0x00, command)
    except Exception as exc:
        print(f"  key {key}: FAILED {exc}")
        continue
    run_for(25_000_000)
    new_uart = text()[before:].strip()
    print(f"  key {key}: sent={sent} new_uart={new_uart[:90]!r}")
    shot(f"{index:02d}-{key}.png")
print("---- UART ----")
print(text())
