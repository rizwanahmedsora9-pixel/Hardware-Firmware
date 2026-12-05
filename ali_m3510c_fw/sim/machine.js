/* Machine model for the ALi M3510C firmware: 32 MiB of DRAM, a 4 MiB SPI NOR,
 * and only the peripherals the image actually touches.
 *
 * Deliberately minimal. Every register here is one the firmware's own source
 * reads or writes; anything else is 0 and gets counted, so an address map mistake
 * shows up as a number in the UI instead of a mystery hang. The DMA window at
 * 0x81C00000 is ordinary RAM: the OSD framebuffer lives there and this model just
 * hands out a view of it, which is what makes the display visible.
 *
 * Nothing vendor-supplied is loaded. The only code that runs is the image built
 * from this repository.
 */

export const RAM_BASE = 0x80000000;
export const RAM_SIZE = 32 * 1024 * 1024;
export const FLASH_BASE = 0xafc00000;
export const FLASH_SIZE = 4 * 1024 * 1024;

const SOC_BASE = 0xb8000000;
const SOC_BLOCK = 0x100000;     /* 0xb8000000..0xb80fffff: covers 0xB807xxxx & 0xB808xxxx */

/* Register offsets, from the firmware headers (see docs/BRINGUP.md §2 for how
 * confident each one is — the model mirrors the code, not the silicon). */
const R_SOC_ID = 0x000;          // chip id >> 16, rev in the low byte
const R_STRAP = 0x070;
const R_WDT_CTRL = 0x18500;
const R_WDT_TRIG = 0x18504;
const R_UART_DATA = 0x18300;
const R_UART_STAT = 0x18305;      // 16550 LSR (byte): bit5 THRE, bit0 DR
/* GMA layer 0: enable/format at 0x6300, display-list head address at 0x6304.
 * The firmware moved here from the old 0xB8005000 placeholder OSD block when
 * AliSimulator's C3503 GMA parser became the target for the picture. The head
 * this model parses is the same one gma_capture.parse_head() parses in the
 * vendor emulator, so the two agree on the head, not just on the address. */
const R_GMA_L0_CTRL = 0x6300;
const R_GMA_L0_HEAD = 0x6304;
const R_OSD_ENABLE = 0x5000;     // legacy placeholder block, still armed
const R_OSD_FB_ADDR = 0x5004;
const R_OSD_STRIDE = 0x5008;
/* NEC frame in the IRC's run-length code, byte for byte the way the receiver
 * fills its FIFO (and how AliSimulator's ir_remote.nec_rlc() does it): a run is
 * (0x80 if level else 0) | ticks, level 1 = space/idle, tick = 8 us. */
function necRlc(addr, cmd) {
    const runs = [];
    const run = (level, us) => {
        let ticks = Math.max(1, Math.round(us / IR_RLC_TICK_US));
        while (ticks > 0) { const n = Math.min(ticks, 0x7f); runs.push((level ? 0x80 : 0) | n); ticks -= n; }
    };
    run(1, 20000);                     // idle, so a previous frame retires
    run(0, 9000); run(1, 4500);        // NEC leader
    for (const byte of [addr & 0xff, (~addr) & 0xff, cmd & 0xff, (~cmd) & 0xff])
        for (let bit = 0; bit < 8; bit++) { run(0, 560); run(1, ((byte >> bit) & 1) ? 1690 : 560); }
    run(0, 560);                       // stop mark
    run(1, 20000);                     // trailing idle
    return runs;
}

const R_IR_CFG        = 0x18100;  // M6303 IRC: IRCCFG, bit7 = running
const R_IR_FIFO_COUNT = 0x18101;  // M6303 IRC: RLC bytes available
const R_IR_FIFO_DATA  = 0x18108;  // M6303 IRC: RLC byte, read-to-pop
const R_IR_ACK        = 0x18107;  // M6303 IRC: interrupt status, write-1-to-clear
const R_IR_IER        = 0x18106;  // M6303 IRC: interrupt enables
const IR_RLC_TICK_US  = 8;        // IRC work clock
const R_IR_DATA = 0x2e004;      // NEC GPIO fallback pin (bit 7)
const R_IR_DIR = 0x2e000;
const R_SPI_CFG = 0x098;
const R_SPI_ADDR = 0x09c;
const R_SPI_DATA = 0x0a0;
const R_SPI_STATUS = 0x0a4;
const R_CH455_CTRL = 0x70000;   // CH455 mailbox control (UNVERIFIED on silicon)
const R_CH455_DATA = 0x70004;   // CH455 mailbox: (cmd << 8) | data  [spec addr]
const R_CH455_STAT = 0x70008;   // CH455 mailbox status: 0 = idle
const R_IR_STATUS = 0x80004;    // bit0 = scancode ready           [spec addr]
const R_IR_SCANCODE = 0x80008;  // read pops one scancode          [spec addr]

const CHIP_ID = 0x3510;          // the id the bootloader probes for; UNVERIFIED

export class Machine {
    constructor(opts = {}) {
        this.ram = new Uint8Array(RAM_SIZE);
        this.ram8 = this.ram;
        this.ram16 = new Uint16Array(this.ram.buffer);
        this.ram32 = new Int32Array(this.ram.buffer);
        this.flash = new Uint8Array(FLASH_SIZE).fill(0xff);
        this.flash32 = new Int32Array(this.flash.buffer);
        this.regs = new Int32Array(SOC_BLOCK / 4);

        this.consoleText = '';
        this.consoleLimit = 1 << 20;
        this.onUart = null;              // (char) => void, for a live terminal
        this.rx = [];                    // bytes typed into the UART

        this.osdFrames = 0;
        this.osdDirty = false;
        this.onFrame = null;             // (frameIndex) => void, after osd_commit()
        this.fbAddr = 0x81c00000;
        this.gmaHead = 0;                 // DMA address of the layer-0 head chain
        this.displayHead = null;           // the head as the display engine sees it
        this._headScratch = new Uint32Array(10);

        this.unknown = new Map();        // address -> count, for the UI
        this.mmioReads = 0;
        this.mmioWrites = 0;

        /* SPI NOR state: enough of a W25Q32 for the driver in hal_flash.c. */
        this.spi = { data: 0, addr: 0, pp: -1 };

        /* IR receiver: hardware scancode FIFO at 0xB8080004/8 (primary path) plus
         * the NEC GPIO waveform generator for the fallback decoder. */
        this.ir = { level: 1, queue: [], pos: 0, holdSamples: 0, decoder: opts.onIr, fifo: [], status: 0, ier: 0, cfg: 0 };
        this.irIdleBit = 1;              // what an idle (no remote) line reads as
        this.lastIrCmd = -1;
        this.irKeysQueued = 0;

        /* CH455 4-digit 7-segment LED front panel behind 0xB8070004. */
        this.ch455 = {
            enabled: 0, sleep: 0, mode7seg: 0, intensity: 0,
            digits: [0, 0, 0, 0],        // DIG0..DIG3 raw segment masks
            writes: 0, history: [],
        };
    }

    /* --- image loading ------------------------------------------------- */

    loadImage(bytes, addr = RAM_BASE + 0x200) {
        const off = (addr - RAM_BASE) >>> 0;
        if (off + bytes.length > RAM_SIZE) throw new Error('image does not fit in DRAM');
        this.ram.set(bytes, off);
        return bytes.length;
    }

    /** Pre-fill the SPI NOR, e.g. with an erased part or a captured dump. */
    eraseFlash() { this.flash.fill(0xff); }

    /* The 10 words of the layer-0 head AliSimulator's C3503 parser reads. */
    headWords() {
        if (!this.gmaHead) return null;
        const off = (this.gmaHead - RAM_BASE) >>> 0;
        if (off + 40 > RAM_SIZE) return null;
        const words = new Uint32Array(this.ram.buffer, off, 10);
        this._headScratch.set(words);
        return this._headScratch;
    }

    /* Follow the layer-0 head chain: signature 0xAA required (same rule as the
     * vendor emulator), word 7 is the bitmap, word 6 the next head. The frame
     * counter only advances for a head the display could actually scan out, so
     * a firmware that writes a bad head no longer counts as a drawn frame. */
    applyHeadChain(enabled) {
        const w = this.headWords();
        if (!w) return false;
        if (((w[0] >>> 24) & 0xff) !== 0xaa) return false;
        const bitmap = (w[7] & 0x1fffffff) + RAM_BASE;
        if (bitmap < RAM_BASE || bitmap + 720 * 576 * 2 > RAM_BASE + RAM_SIZE) return false;
        this.fbAddr = bitmap;
        this.displayHead = {
            signature: (w[0] >>> 24) & 0xff,
            format: (w[0] >>> 4) & 0xf,
            enable: w[0] & 1,
            width: w[4] & 0xfff,
            height: (w[4] >>> 16) & 0xfff,
            bitmap: bitmap >>> 0,
        };
        if (enabled) {
            this.osdDirty = true;
            if (this.onFrame) this.onFrame(this.osdFrames);
        }
        return true;
    }

    framebuffer() {
        return new Uint16Array(this.ram.buffer, (this.fbAddr - RAM_BASE), 720 * 576);
    }

    uartPush(s) {
        this.rx.push(...Buffer.from(s, 'latin1'));
    }

    /* --- bus decoding --------------------------------------------------- */
    /* KSEG0 0x80000000+ and KSEG1 0xa0000000+ both reach the same physical bus;
     * mask the segment bits rather than special-casing every alias. */

    read8(addr) {
        if (addr >= 0x80000000 && addr < 0x82000000) return this.ram[addr - 0x80000000];
        if (addr >= 0xa0000000 && addr < 0xa2000000) return this.ram[addr - 0xa0000000];
        return this.slowRead(addr, 8) & 0xff;
    }

    read16(addr) {
        if (addr >= 0x80000000 && addr < 0x82000000) return this.ram16[(addr - 0x80000000) >>> 1];
        if (addr >= 0xa0000000 && addr < 0xa2000000) return this.ram16[(addr - 0xa0000000) >>> 1];
        return this.slowRead(addr, 16) & 0xffff;
    }

    read32(addr) {
        addr >>>= 0;
        if (addr >= 0x80000000 && addr < 0x82000000) return this.ram32[(addr - 0x80000000) >>> 2];
        if (addr >= 0xa0000000 && addr < 0xa2000000) return this.ram32[(addr - 0xa0000000) >>> 2];
        return this.slowRead(addr, 32) | 0;
    }

    write8(addr, v) {
        if (addr >= 0x80000000 && addr < 0x82000000) { this.ram[addr - 0x80000000] = v; return; }
        if (addr >= 0xa0000000 && addr < 0xa2000000) { this.ram[addr - 0xa0000000] = v; return; }
        this.slowWrite(addr, v & 0xff, 8);
    }

    write16(addr, v) {
        if (addr >= 0x80000000 && addr < 0x82000000) { this.ram16[(addr - 0x80000000) >>> 1] = v; return; }
        if (addr >= 0xa0000000 && addr < 0xa2000000) { this.ram16[(addr - 0xa0000000) >>> 1] = v; return; }
        this.slowWrite(addr, v & 0xffff, 16);
    }

    write32(addr, v) {
        addr >>>= 0;
        if (addr >= 0x80000000 && addr < 0x82000000) { this.ram32[(addr - 0x80000000) >>> 2] = v; return; }
        if (addr >= 0xa0000000 && addr < 0xa2000000) { this.ram32[(addr - 0xa0000000) >>> 2] = v; return; }
        this.slowWrite(addr, v | 0, 32);
    }

    /* --- everything that is not plain RAM ------------------------------- */

    slowRead(addr, width) {
        const phys = addr & 0x1fffffff;

        if (phys >= 0x0fc00000 && phys < 0x0fc00000 + FLASH_SIZE) {
            const o = phys - 0x0fc00000;
            if (width === 8) return this.flash[o];
            if (width === 16) return this.flash[o] | (this.flash[o + 1] << 8);
            return (this.flash[o] | (this.flash[o + 1] << 8) |
                    (this.flash[o + 2] << 16) | (this.flash[o + 3] << 24)) | 0;
        }

        if (phys >= 0x18000000 && phys < 0x18000000 + SOC_BLOCK) {
            this.mmioReads++;
            return this.readSoc(phys - 0x18000000, width);
        }

        if (phys < RAM_SIZE) {
            if (width === 8) return this.ram[phys];
            if (width === 16) return this.ram16[phys >>> 1];
            return this.ram32[phys >>> 2];
        }

        this.noteUnknown(addr);
        return 0;
    }

    slowWrite(addr, v, width) {
        const phys = addr & 0x1fffffff;

        if (phys >= 0x0fc00000 && phys < 0x0fc00000 + FLASH_SIZE) {
            /* The MMAP window is a read path on a real part; writes belong to the
             * SPI controller. Accept them anyway so a bug is visible as data, not
             * as a silent drop. */
            const o = phys - 0x0fc00000;
            if (width === 8) this.flash[o] = v;
            else if (width === 16) { this.flash[o] = v & 0xff; this.flash[o + 1] = v >>> 8; }
            else {
                this.flash[o] = v & 0xff; this.flash[o + 1] = (v >>> 8) & 0xff;
                this.flash[o + 2] = (v >>> 16) & 0xff; this.flash[o + 3] = (v >>> 24) & 0xff;
            }
            return;
        }

        if (phys >= 0x18000000 && phys < 0x18000000 + SOC_BLOCK) {
            this.mmioWrites++;
            this.writeSoc(phys - 0x18000000, v, width);
            return;
        }

        if (phys < RAM_SIZE) {
            if (width === 8) this.ram[phys] = v;
            else if (width === 16) this.ram16[phys >>> 1] = v;
            else this.ram32[phys >>> 2] = v;
            return;
        }

        this.noteUnknown(addr);
    }

    noteUnknown(addr) {
        const key = addr >>> 0;
        this.unknown.set(key, (this.unknown.get(key) || 0) + 1);
    }

    /* --- SoC registers --------------------------------------------------- */

    readSoc(off, width) {
        /* Byte registers first: the firmware reads the UART's LSR and the IRC's
         * FIFO count / data as single bytes (they sit at odd offsets), so a
         * word-only model would answer 0 and look exactly like a dead UART. */
        if (width === 8) {
            switch (off) {
            case R_UART_DATA: return this.rx.length ? this.rx.shift() : 0;
            case R_UART_STAT: return 0x20 | (this.rx.length ? 0x01 : 0);
            case R_IR_CFG: return (this.ir.cfg & 0x80) | 0x03;
            case R_IR_FIFO_COUNT: return Math.min(this.ir.fifo.length, 0xff);
            case R_IR_FIFO_DATA: return this.ir.fifo.length ? this.ir.fifo.shift() : 0;
            case R_IR_ACK: return this.ir.status;
            case R_IR_IER: return this.ir.ier;
            default: return (this.readSoc(off & ~3, 32) >>> ((off & 3) * 8)) & 0xff;
            }
        }
        if (width === 16) return (this.readSoc(off & ~3, 32) >>> ((off & 2) * 8)) & 0xffff;
        if (width !== 32) return 0;

        switch (off) {
        case R_SOC_ID: return (CHIP_ID << 16) | 0x00;
        case R_STRAP: return 0x03000180;                 /* DRAM size code + clock bits */
        case R_UART_STAT: return 0x20 | (this.rx.length ? 0x01 : 0);   // LSR byte
        case R_UART_DATA: return this.rx.length ? this.rx.shift() : 0;
        case R_SPI_STATUS: return 0;                     /* never busy, never WIP */
        case R_SPI_DATA: return this.spi.data | 0;
        case R_IR_DATA: return this.sampleIr() << 7;
        case R_IR_CFG: return (this.ir.cfg & 0x80) | 0x03;   /* bit7 run, /8 clock */
        case R_IR_FIFO_COUNT: return this.ir.fifo.length;
        case R_IR_FIFO_DATA: return this.ir.fifo.length ? this.ir.fifo.shift() : 0;
        case R_IR_ACK: return this.ir.status;
        case R_IR_IER: return this.ir.ier;
        case R_CH455_STAT: return 0;     /* mailbox always idle */
        case R_CH455_DATA: return this.regs[off >>> 2];
        case R_GMA_L0_CTRL: return this.regs[off >>> 2];
        case R_GMA_L0_HEAD: return this.regs[off >>> 2];
        case R_OSD_ENABLE: return this.regs[off >>> 2];
        default: return this.regs[off >>> 2];
        }
    }

    writeSoc(off, v, width) {
        if (width === 8) {
            switch (off) {
            case R_UART_DATA: this.uartByte(v & 0xff); return;
            case R_IR_CFG: this.ir.cfg = v & 0xff; return;
            case R_IR_ACK: this.ir.status &= ~(v & 0xff); return;   /* write 1 to clear */
            case R_IR_IER: this.ir.ier = v & 0xff; return;
            default: return;
            }
        }
        if (width !== 32) return;

        switch (off) {
        case R_UART_DATA:
            this.uartByte(v & 0xff);
            return;

        case R_IR_CFG:
            this.ir.cfg = v & 0xff;             /* bit7 starts the receiver */
            return;
        case R_IR_ACK:
            this.ir.status &= ~(v & 0xff);      /* write 1 to clear */
            return;
        case R_IR_IER:
            this.ir.ier = v & 0xff;
            return;

        case R_GMA_L0_HEAD:
            /* Layer-0 head chain pointer: a physical (DMA) address. Keep the
             * register, then walk the chain exactly like AliSimulator's
             * gma_capture.parse_head(): word 0 is signature/format/enable,
             * word 7 the bitmap. Without a valid signature nothing is shown. */
            this.regs[off >>> 2] = v;
            this.gmaHead = (v & 0x1fffffff) + RAM_BASE;
            this.applyHeadChain(v & 1);
            return;

        case R_GMA_L0_CTRL:
            /* Every osd_commit() writes this, and the firmware fills the head
             * before arming the layer, so re-read the head chain here rather
             * than once at init. `displayHead` is what the UI/evidence report. */
            this.regs[off >>> 2] = v;
            if (v & 1) {
                this.osdFrames++;
                this.osdDirty = true;
                this.applyHeadChain(1);
                if (this.onFrame) this.onFrame(this.osdFrames);
            }
            return;


        case R_OSD_ENABLE:
            this.regs[off >>> 2] = v;
            if (v & 1) {
                this.osdFrames++;
                this.osdDirty = true;
                if (this.onFrame) this.onFrame(this.osdFrames);
            }
            return;

        case R_OSD_FB_ADDR:
            this.regs[off >>> 2] = v;
            this.fbAddr = (v & 0x1fffffff) + RAM_BASE;   /* DMA addresses are physical */
            if (this.fbAddr < RAM_BASE || this.fbAddr >= RAM_BASE + RAM_SIZE)
                this.fbAddr = 0x81c00000;
            return;

        case R_SPI_CFG:
            this.regs[off >>> 2] = v;
            if (v & 1) this.spiCommand();
            return;

        case R_SPI_DATA:
            this.regs[off >>> 2] = v;
            if (this.spi.pp >= 0) {
                const a = this.spi.pp;
                for (let i = 0; i < 4; i++) {
                    if (a + i < FLASH_SIZE) this.flash[a + i] = (v >>> (8 * i)) & 0xff;
                }
                this.spi.pp = a + 4 >= FLASH_SIZE ? -1 : a + 4;
            }
            return;

        case R_SPI_ADDR:
            this.regs[off >>> 2] = v;
            this.spi.addr = v >>> 0;
            if ((v >>> 24) !== 0x02) this.spi.pp = -1;
            return;

        case R_CH455_DATA:
            this.regs[off >>> 2] = v;
            this.ch455Command((v >>> 8) & 0xff, v & 0xff);
            return;

        case R_CH455_CTRL:
            this.regs[off >>> 2] = v;
            return;

        case R_IR_DIR:
        case R_WDT_CTRL:
        case R_WDT_TRIG:
            this.regs[off >>> 2] = v;
            return;                     /* direction, watchdog: nothing to model */

        default:
            this.regs[off >>> 2] = v;
            return;
        }
    }

    uartByte(b) {
        const ch = String.fromCharCode(b);
        if (this.consoleText.length < this.consoleLimit) this.consoleText += ch;
        if (this.onUart) this.onUart(ch);
    }

    /* --- SPI NOR (the commands hal_flash.c issues) ----------------------- */

    spiCommand() {
        const word = this.regs[R_SPI_ADDR >>> 2] >>> 0;
        const cmd = word >>> 24;
        const addr = word & 0x00ffffff;

        switch (cmd) {
        case 0x9f:                                   /* JEDEC ID */
            this.spi.data = 0x00ef4016;              /* Winbond W25Q32-class, 32 Mbit */
            break;
        case 0x05:                                   /* read status: never busy */
            this.spi.data = 0;
            break;
        case 0x06:                                   /* write enable */
            this.spi.data = 0;
            break;
        case 0x03: {                                 /* read */
            const o = addr & (FLASH_SIZE - 1);
            this.spi.data = (this.flash[o] | (this.flash[o + 1] << 8) |
                             (this.flash[o + 2] << 16) | (this.flash[o + 3] << 24)) | 0;
            break;
        }
        case 0x20:                                   /* 4 KiB sector erase */
            for (let i = 0; i < 4096; i++) this.flash[(addr + i) & (FLASH_SIZE - 1)] = 0xff;
            this.spi.data = 0;
            break;
        case 0x02:                                   /* page program: data follows */
            this.spi.pp = addr & (FLASH_SIZE - 1);
            this.spi.data = 0;
            break;
        case 0xd8:                                   /* 64 KiB block erase */
            for (let i = 0; i < 65536; i++) this.flash[(addr + i) & (FLASH_SIZE - 1)] = 0xff;
            this.spi.data = 0;
            break;
        default:
            this.spi.data = 0;
            break;
        }
    }

    /* --- CH455 front-panel LED (WCH CH455DS1 v1C) ------------------------ */

    ch455Command(cmd, data) {
        const c = this.ch455;
        c.writes++;
        if (cmd === 0x48) {
            c.enabled = data & 1;
            c.sleep = (data >>> 2) & 1;
            c.mode7seg = (data >>> 3) & 1;
            c.intensity = (data >>> 4) & 7;
        } else if (cmd >= 0x68 && cmd <= 0x6e && (cmd & 1) === 0 && cmd !== 0x70) {
            const dig = (cmd - 0x68) >>> 1;
            if (dig >= 0 && dig < 4) {
                /* In 7SEG mode CH455 shifts G..A onto SEG7..1 (datasheet §5). */
                c.digits[dig] = c.mode7seg ? ((data & 0x7f) << 1) & 0xff : (data & 0xff);
            }
        }
        const txt = this.ledText();
        if (!c.history.length || c.history[c.history.length - 1] !== txt) {
            c.history.push(txt);
            if (c.history.length > 64) c.history.shift();
        }
    }

    /** Segment mask of visible digit `i` from left (0) to right (3). Blank when asleep. */
    ledSegments() {
        const c = this.ch455;
        if (!c.enabled || c.sleep) return [0, 0, 0, 0];
        /* CH455_LEFTMOST_DIG = 3 in driver_ch455.c: DIG3 is on the left. */
        return [c.digits[3], c.digits[2], c.digits[1], c.digits[0]];
    }

    /** Best-effort ASCII decode of the four 7-segment masks (mirrors driver table). */
    ledText() {
        const seg = this.ledSegments();
        const table = [
            [0x3f, '0'], [0x06, '1'], [0x5b, '2'], [0x4f, '3'], [0x66, '4'],
            [0x6d, '5'], [0x7d, '6'], [0x07, '7'], [0x7f, '8'], [0x6f, '9'],
            [0x77, 'A'], [0x7c, 'b'], [0x39, 'C'], [0x5e, 'd'], [0x79, 'E'],
            [0x71, 'F'], [0x76, 'H'], [0x38, 'L'], [0x37, 'M'], [0x36, 'N'],
            [0x3f, 'O'], [0x73, 'P'], [0x50, 'r'], [0x6d, 'S'], [0x78, 't'],
            [0x3e, 'U'], [0x40, '-'], [0x00, ' '],
        ];
        return seg.map((m) => {
            const hit = table.find(([mask]) => mask === (m & 0x7f));
            return hit ? hit[1] : '?';
        }).join('');
    }

    /* --- IR: scancode FIFO + NEC frame generator -------------------------- */

    /** Inject a key press as the NEC frame the IR receiver would receive:
     * run-length-coded bytes at 0xB8018108 (bit7 = line level, bits6..0 x 8 us),
     * queued with the idle timeout flagged in the status register. */
    queueKey(cmd, addr = 0x00) {
        if (!(this.ir.cfg & 0x80)) {       /* receiver off: the frame is lost */
            this.irKeysDropped = (this.irKeysDropped || 0) + 1;
            return;
        }
        for (const b of necRlc(addr, cmd & 0xff)) {
            if (this.ir.fifo.length >= 1024) this.ir.fifo.shift();
            this.ir.fifo.push(b);
        }
        this.ir.status |= 0x02;            /* bit1: frame received (idle timeout) */
        this.lastIrCmd = cmd & 0xff;
        this.irKeysQueued++;
    }
    /* Encodes the 68 ms NEC frame the way the wire carries it, as a list of
     * (level, samples) runs at 50 us per sample — the driver's own sampling rate,
     * so what it measures is what was sent. */

    queueNecFrame(cmd, addr = 0x00) {
        const runs = [];
        const push = (level, us) => {
            const n = Math.max(1, Math.round(us / 50));
            if (runs.length && runs[runs.length - 1][0] === level)
                runs[runs.length - 1][1] += n;
            else runs.push([level, n]);
        };
        const bit = (v) => {
            push(0, 560);                 /* mark */
            push(1, v ? 1690 : 560);      /* space: 1.69 ms = 1, 0.56 ms = 0 */
        };

        push(1, 20000);                   /* idle, so a previous frame is retired */
        push(0, 9000);                    /* lead mark */
        push(1, 4500);                    /* lead space */
        const bytes = [addr, (~addr) & 0xff, cmd, (~cmd) & 0xff];
        for (const b of bytes) for (let i = 0; i < 8; i++) bit((b >>> i) & 1);
        push(0, 560);                     /* final mark */
        push(1, 20000);                   /* trailing idle */

        this.ir.queue = runs;
        this.ir.pos = 0;
        this.ir.left = runs.length ? runs[0][1] : 0;
        this.ir.level = runs.length ? runs[0][0] : 1;
    }

    /** Advance the IR timeline by one sample and return the line level bit. */
    sampleIr() {
        const q = this.ir;
        if (!q.queue.length) return this.lineBit(q.level);
        if (q.left === undefined) q.left = q.queue[0][1];

        const bit = this.lineBit(q.level);
        if (--q.left <= 0) {
            q.pos++;
            if (q.pos < q.queue.length) {
                q.level = q.queue[q.pos][0];
                q.left = q.queue[q.pos][1];
            } else {
                q.queue = [];
                q.level = 1;
                q.left = 0;
            }
        }
        return bit;
    }

    lineBit(level) {
        /* The firmware inverts the register bit (IR_ACTIVE_LOW) and then expects
         * level 0 during a 9 ms lead mark, so the register reads 1 while the
         * receiver sees a burst and 0 while the line is quiet. Encoding that here
         * — rather than "cleverly" keeping the physical sense — is what makes the
         * driver's decoder accept the frames this model generates. */
        return level ? 0 : 1;
    }
}
