"""Boot this firmware in AliSimulator (the real ALi C3503 model) and drive it.

    ALISIM_SRC=/path/to/AliSimulator_Repacked_Remote_App/src \
        python3 tools/alisim_boot.py build/llvm/ali_m3510c_fw.bin shots "" 
    ... build/llvm/ali_m3510c_fw.bin shots 09,19,40     (MENU, DOWN, UP)

Our tree emits a flat maincode payload, not a flash dump with the board's
bootloader, so this harness replays the one step the missing bootloader does:
copy the payload to 0x80000200 and jump there. Everything after that -- CPU,
RAM, MMIO, the 16550 UART, the M6303 IR receiver, timers -- is the emulator's.

Keys are given as hex scancodes and sent as real NEC frames (ir_send_nec), the
same way a handset drives the receiver, because this firmware has no vendor key
table for press_key() to fingerprint.
"""
import os, sys, time, numpy as np
sys.path.insert(0, os.environ.get("ALISIM_SRC", "AliSimulator_Repacked_Remote_App/src"))
from simulator import AliMipsSimulator
from uc_const import UC_MIPS_REG_PC, UC_MIPS_REG_RA

IMG = sys.argv[1]
SHOTS = sys.argv[2] if len(sys.argv) > 2 else "/tmp/alisim_run/shots"
KEYS  = sys.argv[3].split(",") if len(sys.argv) > 3 and sys.argv[3] else []
os.makedirs(SHOTS, exist_ok=True)

log, uart = [], []
sim = AliMipsSimulator(rom_size=4*1024*1024, ram_size=32*1024*1024, log_handler=log.append)
sim.setSPIDump(False); sim.setI2CDump(False)
sim.loadFile(IMG, chip="C3503")
img = open(IMG, 'rb').read(); E = 0x80000200
sim.mu.mem_write(E, img); sim._rescan_cp0_sites([(E, len(img))])
sim.mu.reg_write(UC_MIPS_REG_PC, E); sim.mu.reg_write(UC_MIPS_REG_RA, 0)
sim.uart_callback = lambda ch: uart.append(ch)
def text(): return "".join(uart)

def run_for(n):
    target = sim.instruction_count + n
    while sim.instruction_count < target:
        sim.run(max_instructions=min(target, sim.instruction_count + 5_000_000))

import gma_capture
def shot(name):
    fb = np.frombuffer(bytes(sim.mu.mem_read(0x81C00000, 720*576*2)), dtype=np.uint16).reshape(576,720)
    v = fb.astype(np.uint32); m = (v & 0x8000) != 0
    r=((v>>10)&0x1f); g=((v>>5)&0x1f); b=(v&0x1f)
    rgb = np.zeros((576,720,3), np.uint8)
    rgb[...,0]=np.where(m,(r<<3)|(r>>2),8); rgb[...,1]=np.where(m,(g<<3)|(g>>2),12); rgb[...,2]=np.where(m,(b<<3)|(b>>2),18)
    path = os.path.join(SHOTS, name)
    gma_capture.save_png(path, rgb)
    print(f"  shot {name}: {int(m.sum())} opaque px")
    return path

t0=time.time()
while sim.instruction_count < 300_000_000 and "init complete" not in text():
    run_for(5_000_000)
print(f"boot: {'init complete' in text()}  {sim.instruction_count:,} insns, {time.time()-t0:.1f}s")
shot("00-boot.png")
for k in KEYS:
    before = len(text())
    # Send the NEC frame the handset sends: our own spec scancode as the command
    # byte, address 0x00 (the five spec codes are already the NEC command bytes).
    cmd = int(k, 16) if all(c in "0123456789abcdefABCDEF" for c in k) else None
    try:
        if cmd is not None:
            sim.ir_send_nec(0x00, cmd, label=f"scancode 0x{cmd:02X}")
            sent = (0x00, cmd)
        else:
            sent = sim.press_key(k)
    except Exception as e: print(f"  key {k}: FAILED {e}"); continue
    run_for(25_000_000)
    print(f"  key {k}: sent={sent} new_uart={text()[before:].strip()[:90]!r}")
    shot(f"{KEYS.index(k)+1:02d}-{k}.png")
print("---- UART ----"); print(text())
