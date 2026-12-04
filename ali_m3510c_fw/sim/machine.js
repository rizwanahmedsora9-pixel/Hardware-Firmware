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
const SOC_BLOCK = 0x40000;      /* 0xb8000000..0xb803ffff: the IR block sits at 0x2e000 */

/* Register offsets, from the firmware headers (see docs/BRINGUP.md §2 for how
 * confident each one is — the model mirrors the code, not the silicon). */
const R_SOC_ID = 0x000;          // chip id >> 16, rev in the low byte
const R_STRAP = 0x070;
const R_WDT_CTRL = 0x18500;
const R_WDT_TRIG = 0x18504;
const R_UART_DATA = 0x18300;
const R_UART_STAT = 0x18304;
const R_OSD_ENABLE = 0x5000;
const R_OSD_FB_ADDR = 0x5004;
const R_OSD_STRIDE = 0x5008;
const R_IR_DATA = 0x2e004;
const R_IR_DIR = 0x2e000;
const R_SPI_CFG = 0x098;
const R_SPI_ADDR = 0x09c;
const R_SPI_DATA = 0x0a0;
const R_SPI_STATUS = 0x0a4;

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
        this.fbAddr = 0x81c00000;

        this.unknown = new Map();        // address -> count, for the UI
        this.mmioReads = 0;
        this.mmioWrites = 0;

        /* SPI NOR state: enough of a W25Q32 for the driver in hal_flash.c. */
        this.spi = { data: 0, addr: 0, pp: -1 };

        /* IR receiver. The line idles high; a queued NEC frame drives it low for
         * marks. One sample = 50 us, which is exactly the step ir_poll() uses. */
        this.ir = { level: 1, queue: [], pos: 0, holdSamples: 0, decoder: opts.onIr };
        this.irIdleBit = 1;              // what an idle (no remote) line reads as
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
        if (width !== 32) return 0;

        switch (off) {
        case R_SOC_ID: return (CHIP_ID << 16) | 0x00;
        case R_STRAP: return 0x03000180;                 /* DRAM size code + clock bits */
        case R_UART_STAT: return 0x20 | (this.rx.length ? 0x01 : 0);
        case R_UART_DATA: return this.rx.length ? this.rx.shift() : 0;
        case R_SPI_STATUS: return 0;                     /* never busy, never WIP */
        case R_SPI_DATA: return this.spi.data | 0;
        case R_IR_DATA: return this.sampleIr() << 7;
        case R_OSD_ENABLE: return this.regs[off >>> 2];
        default: return this.regs[off >>> 2];
        }
    }

    writeSoc(off, v, width) {
        if (width !== 32) return;

        switch (off) {
        case R_UART_DATA:
            this.uartByte(v & 0xff);
            return;

        case R_OSD_ENABLE:
            this.regs[off >>> 2] = v;
            if (v & 1) { this.osdFrames++; this.osdDirty = true; }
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

    /* --- IR: an NEC frame generator -------------------------------------- */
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
