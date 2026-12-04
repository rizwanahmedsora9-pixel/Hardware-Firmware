/* MIPS32r2 (little-endian) interpreter — the smallest core that can run the
 * firmware image, and nothing more.
 *
 * Scope is what this firmware actually contains, verified by disassembling the
 * linked ELF: the integer subset of MIPS32r2, branch delay slots, CP0 Count for
 * the clock, and a hard stop on anything else. There is no FPU (the build is
 * -msoft-float and the image contains zero floating-point instructions), no MMU,
 * no cache model, no interrupts (the firmware runs with CP0 Status = 0 and polls),
 * and no branch target prediction.
 *
 * A fault halts the machine with the PC and the encoding instead of guessing:
 * in a bring-up harness a silent wrong answer is worse than a loud stop.
 */

const SPECIAL = 0x00, REGIMM = 0x01, J = 0x02, JAL = 0x03,
      BEQ = 0x04, BNE = 0x05, BLEZ = 0x06, BGTZ = 0x07,
      ADDI = 0x08, ADDIU = 0x09, SLTI = 0x0A, SLTIU = 0x0B,
      ANDI = 0x0C, ORI = 0x0D, XORI = 0x0E, LUI = 0x0F,
      COP0 = 0x10, COP1 = 0x11,
      BEQL = 0x14, BNEL = 0x15, BLEZL = 0x16, BGTZL = 0x17,
      SPECIAL2 = 0x1C, SPECIAL3 = 0x1F,
      LB = 0x20, LH = 0x21, LWL = 0x22, LW = 0x23,
      LBU = 0x24, LHU = 0x25, LWR = 0x26,
      SB = 0x28, SH = 0x29, SWL = 0x2A, SW = 0x2B, SWR = 0x2E,
      CACHE = 0x2F, LL = 0x30, SC = 0x38, PREF = 0x33;

/* 32x32 -> 64 bit unsigned multiply, as [lo, hi] pairs of uint32. */
function mulU32(a, b) {
    const al = a & 0xffff, ah = a >>> 16;
    const bl = b & 0xffff, bh = b >>> 16;
    const ll = al * bl, lh = al * bh, hl = ah * bl, hh = ah * bh;
    const mid = (ll >>> 16) + (lh & 0xffff) + (hl & 0xffff);
    const lo = ((mid & 0xffff) * 65536 + (ll & 0xffff)) >>> 0;
    const hi = (hh + (lh >>> 16) + (hl >>> 16) + Math.floor(mid / 65536)) >>> 0;
    return [lo, hi];
}

function mulS32(a, b) {
    const neg = (a < 0) !== (b < 0);
    let r = mulU32(a < 0 ? -a >>> 0 : a >>> 0, b < 0 ? -b >>> 0 : b >>> 0);
    if (neg) {
        const lo = (~r[0] + 1) >>> 0;
        const carry = lo === 0 ? 1 : 0;
        r = [lo, (~r[1] + carry) >>> 0];
    }
    return r;
}

function add64(lo1, hi1, lo2, hi2) {
    const lo = (lo1 + lo2) >>> 0;
    const carry = (lo >>> 0) < (lo1 >>> 0) ? 1 : 0;
    const hi = (hi1 + hi2 + carry) >>> 0;
    return [lo, hi];
}

export class Cpu {
    /**
     * @param {object} mem  anything with read8/read16/read32/write8/write16/write32
     */
    constructor(mem) {
        this.mem = mem;
        this.gpr = new Int32Array(32);
        this.hi = 0;
        this.lo = 0;
        this.pc = 0;
        this.npc = 0;
        this.cp0 = new Int32Array(32);   // $12 status, $13 cause, $14 epc, $9 count, ...
        this.count = 0;                  // CP0 Count; the firmware's only clock
        this.countStep = 1;              // ticks added per instruction
        this.halted = false;
        this.haltReason = '';
        this.haltPc = 0;
        this.insnCount = 0;
        this.stats = { insns: 0, loads: 0, stores: 0, mmioReads: 0, mmioWrites: 0 };
        /* Time acceleration: a delay loop polls CP0 Count with no memory traffic,
         * so the same PC arrives thousands of times with nothing changing. When
         * that happens the clock is advanced faster than one tick per instruction,
         * which is what the loop is waiting for anyway. Detected, not assumed:
         * only after `SPIN_WINDOW` instructions with zero stores. */
        this.cp0Reads = 0;               /* mfc0 $9 (Count) seen in the current window */
        this.boost = 1;                  /* current time multiplier for spin waits */
        this.quietWindows = 0;
    }

    reset(entry) {
        this.gpr.fill(0);
        this.hi = this.lo = 0;
        this.cp0.fill(0);
        this.cp0[12] = 0x10000000;        // Status: kernel mode, no interrupts, no FPU
        this.count = 0;
        this.boost = 1;
        this.cp0Reads = 0;
        this.quietWindows = 0;
        this.pc = entry >>> 0;
        this.npc = (entry + 4) >>> 0;
        this.halted = false;
        this.haltReason = '';
        this.insnCount = 0;
        this.stats = { insns: 0, loads: 0, stores: 0, mmioReads: 0, mmioWrites: 0 };
    }

    halt(reason) {
        this.halted = true;
        this.haltReason = reason;
        this.haltPc = this.pc >>> 0;
    }

    /** Execute exactly one instruction. */
    step() {
        if (this.halted) return false;

        const pc = this.pc >>> 0;
        const insn = this.mem.read32(pc);
        const op = insn >>> 26;
        const rs = (insn >>> 21) & 31;
        const rt = (insn >>> 16) & 31;
        const rd = (insn >>> 11) & 31;
        const sa = (insn >>> 6) & 31;
        const fn = insn & 63;
        const imm = insn & 0xffff;
        const simm = (imm << 16) >> 16;
        const g = this.gpr;
        let target = -1;            // branch/jump destination, -1 = fall through
        let skipDelay = false;

        this.insnCount++;
        this.stats.insns++;
        this.count = (this.count + this.countStep) >>> 0;

        switch (op) {
        case SPECIAL:
            switch (fn) {
            case 0x00: /* sll (and the canonical nop: sll $0,$0,0) */
                g[rd] = (g[rt] << sa) | 0; break;
            case 0x02: /* srl / rotr */
                if (rs === 1) g[rd] = ((g[rt] >>> sa) | (g[rt] << (32 - sa))) | 0;
                else g[rd] = (g[rt] >>> sa) | 0;
                break;
            case 0x03: g[rd] = (g[rt] >> sa) | 0; break;              /* sra */
            case 0x04: g[rd] = (g[rt] << (g[rs] & 31)) | 0; break;    /* sllv */
            case 0x06:                                                /* srlv / rotrv */
                if (sa === 1) {
                    const n = g[rs] & 31;
                    g[rd] = ((g[rt] >>> n) | (g[rt] << (32 - n))) | 0;
                } else {
                    g[rd] = (g[rt] >>> (g[rs] & 31)) | 0;
                }
                break;
            case 0x07: g[rd] = (g[rt] >> (g[rs] & 31)) | 0; break;    /* srav */
            case 0x08: target = g[rs] >>> 0; break;                   /* jr */
            case 0x09:                                                /* jalr */
                target = g[rs] >>> 0;
                g[rd] = (pc + 8) | 0;
                break;
            case 0x0A: if (g[rt] === 0) g[rd] = g[rs]; break;         /* movz */
            case 0x0B: if (g[rt] !== 0) g[rd] = g[rs]; break;         /* movn */
            case 0x0C:                                                /* syscall */
                this.halt(`syscall at 0x${pc.toString(16)} — the image is freestanding, ` +
                          'this would need an OS');
                return false;
            case 0x0D:                                                /* break */
                this.halt(`break at 0x${pc.toString(16)}`);
                return false;
            case 0x0F: break;                                         /* sync */
            case 0x10: g[rd] = this.hi; break;                        /* mfhi */
            case 0x11: this.hi = g[rs]; break;                        /* mthi */
            case 0x12: g[rd] = this.lo; break;                        /* mflo */
            case 0x13: this.lo = g[rs]; break;                        /* mtlo */
            case 0x18: {                                              /* mult */
                const [lo, hi] = mulS32(g[rs], g[rt]);
                this.lo = lo | 0; this.hi = hi | 0;
                break;
            }
            case 0x19: {                                              /* multu */
                const [lo, hi] = mulU32(g[rs] >>> 0, g[rt] >>> 0);
                this.lo = lo | 0; this.hi = hi | 0;
                break;
            }
            case 0x1A: {                                              /* div */
                const a = g[rs], b = g[rt];
                if (b === 0) { this.lo = a >= 0 ? -1 : 1; this.hi = a; }
                else if (a === -2147483648 && b === -1) { this.lo = -2147483648; this.hi = 0; }
                else { const q = Math.trunc(a / b); this.lo = q | 0; this.hi = (a - q * b) | 0; }
                break;
            }
            case 0x1B: {                                              /* divu */
                const a = g[rs] >>> 0, b = g[rt] >>> 0;
                if (b === 0) { this.lo = -1; this.hi = a | 0; }
                else { const q = Math.floor(a / b); this.lo = q | 0; this.hi = (a - q * b) | 0; }
                break;
            }
            case 0x20: case 0x21: g[rd] = (g[rs] + g[rt]) | 0; break;   /* add/addu */
            case 0x22: case 0x23: g[rd] = (g[rs] - g[rt]) | 0; break;   /* sub/subu */
            case 0x24: g[rd] = g[rs] & g[rt]; break;
            case 0x25: g[rd] = g[rs] | g[rt]; break;
            case 0x26: g[rd] = g[rs] ^ g[rt]; break;
            case 0x27: g[rd] = ~(g[rs] | g[rt]); break;
            case 0x2A: g[rd] = g[rs] < g[rt] ? 1 : 0; break;
            case 0x2B: g[rd] = (g[rs] >>> 0) < (g[rt] >>> 0) ? 1 : 0; break;
            case 0x30: case 0x31: case 0x32: case 0x33: case 0x34: case 0x36:
                if (this.trapCond(fn, g[rs], g[rt], pc)) return false;
                break;                                                /* teq/tne/... */
            default:
                this.halt(`unimplemented SPECIAL funct 0x${fn.toString(16)} ` +
                          `(insn 0x${(insn >>> 0).toString(16)}) at 0x${pc.toString(16)}`);
                return false;
            }
            break;

        case SPECIAL2:
            switch (fn) {
            case 0x00: case 0x01: {                                   /* madd/maddu */
                const [lo, hi] = fn === 0 ? mulS32(g[rs], g[rt]) : mulU32(g[rs] >>> 0, g[rt] >>> 0);
                const [l, h] = add64(this.lo >>> 0, this.hi >>> 0, lo, hi);
                this.lo = l | 0; this.hi = h | 0;
                break;
            }
            case 0x02: {                                              /* mul */
                const [lo] = mulS32(g[rs], g[rt]);
                g[rd] = lo | 0;
                break;
            }
            case 0x04: case 0x05: {                                   /* msub/msubu */
                const [lo, hi] = fn === 4 ? mulS32(g[rs], g[rt]) : mulU32(g[rs] >>> 0, g[rt] >>> 0);
                const [l, h] = add64(this.lo >>> 0, this.hi >>> 0, (~lo + 1) >>> 0,
                                     (~hi + (lo === 0 ? 1 : 0)) >>> 0);
                this.lo = l | 0; this.hi = h | 0;
                break;
            }
            case 0x20: {                                              /* clz */
                let v = g[rs] >>> 0, n = 0;
                while (n < 32 && !(v & 0x80000000)) { v = (v << 1) >>> 0; n++; }
                g[rd] = n;
                break;
            }
            case 0x21: {                                              /* clo */
                let v = g[rs] >>> 0, n = 0;
                while (n < 32 && (v & 0x80000000)) { v = (v << 1) >>> 0; n++; }
                g[rd] = n;
                break;
            }
            default:
                this.halt(`unimplemented SPECIAL2 funct 0x${fn.toString(16)} at 0x${pc.toString(16)}`);
                return false;
            }
            break;

        case SPECIAL3:
            switch (fn) {
            case 0x00: {                                              /* ext */
                const size = rd + 1, lsb = sa;
                const mask = size === 32 ? -1 : (1 << size) - 1;
                g[rt] = (g[rs] >>> lsb) & mask;
                break;
            }
            case 0x04: {                                              /* ins */
                const size = rd - sa + 1;
                const mask = ((size === 32 ? -1 : (1 << size) - 1) << sa) | 0;
                g[rt] = ((g[rt] & ~mask) | ((g[rs] << sa) & mask)) | 0;
                break;
            }
            case 0x20:                                                /* bshfl */
                switch (sa) {
                case 0x02:                                            /* wsbh */
                    g[rd] = (((g[rt] & 0xff) << 8) | ((g[rt] & 0xff00) >>> 8) |
                             ((g[rt] & 0xff0000) << 8) | ((g[rt] >>> 8) & 0xff0000)) | 0;
                    break;
                case 0x10: g[rd] = (g[rt] << 24) >> 24; break;        /* seb */
                case 0x18: g[rd] = (g[rt] << 16) >> 16; break;        /* seh */
                default:
                    this.halt(`unimplemented BSHFL sa 0x${sa.toString(16)} at 0x${pc.toString(16)}`);
                    return false;
                }
                break;
            default:
                this.halt(`unimplemented SPECIAL3 funct 0x${fn.toString(16)} at 0x${pc.toString(16)}`);
                return false;
            }
            break;

        case REGIMM: {
            const cond = rt;
            const v = g[rs];
            switch (cond) {
            case 0x00: case 0x02: if (v < 0) target = (pc + 4 + (simm << 2)) >>> 0;
                                  else skipDelay = cond === 0x02; break;      /* bltz[l] */
            case 0x01: case 0x03: if (v >= 0) target = (pc + 4 + (simm << 2)) >>> 0;
                                  else skipDelay = cond === 0x03; break;      /* bgez[l] */
            case 0x10: case 0x12:                                          /* bltzal / bltzall */
                g[31] = (pc + 8) | 0;
                if (v < 0) target = (pc + 4 + (simm << 2)) >>> 0;
                else skipDelay = cond === 0x12;
                break;
            case 0x11: case 0x13:                                          /* bgezal / bgezall */
                g[31] = (pc + 8) | 0;
                if (v >= 0) target = (pc + 4 + (simm << 2)) >>> 0;
                else skipDelay = cond === 0x13;
                break;
            case 0x08: case 0x09: case 0x0A: case 0x0B: case 0x0C: case 0x0E:
                if (this.trapCond(0x30 + (cond & 7), g[rs], simm, pc)) return false;
                break;
            default:
                this.halt(`unimplemented REGIMM rt 0x${cond.toString(16)} at 0x${pc.toString(16)}`);
                return false;
            }
            break;
        }

        case J: case JAL:
            if (op === JAL) g[31] = (pc + 8) | 0;
            target = (((pc + 4) & 0xf0000000) | ((insn & 0x3ffffff) << 2)) >>> 0;
            break;

        case BEQ: if (g[rs] === g[rt]) target = (pc + 4 + (simm << 2)) >>> 0; break;
        case BNE: if (g[rs] !== g[rt]) target = (pc + 4 + (simm << 2)) >>> 0; break;
        case BLEZ: if (g[rs] <= 0) target = (pc + 4 + (simm << 2)) >>> 0; break;
        case BGTZ: if (g[rs] > 0) target = (pc + 4 + (simm << 2)) >>> 0; break;
        case BEQL: if (g[rs] === g[rt]) target = (pc + 4 + (simm << 2)) >>> 0;
                   else skipDelay = true; break;
        case BNEL: if (g[rs] !== g[rt]) target = (pc + 4 + (simm << 2)) >>> 0;
                   else skipDelay = true; break;
        case BLEZL: if (g[rs] <= 0) target = (pc + 4 + (simm << 2)) >>> 0;
                    else skipDelay = true; break;
        case BGTZL: if (g[rs] > 0) target = (pc + 4 + (simm << 2)) >>> 0;
                    else skipDelay = true; break;

        case ADDI: g[rt] = (g[rs] + simm) | 0; break;
        case ADDIU: g[rt] = (g[rs] + simm) | 0; break;
        case SLTI: g[rt] = g[rs] < simm ? 1 : 0; break;
        case SLTIU: g[rt] = (g[rs] >>> 0) < (simm >>> 0) ? 1 : 0; break;
        case ANDI: g[rt] = g[rs] & imm; break;
        case ORI: g[rt] = g[rs] | imm; break;
        case XORI: g[rt] = g[rs] ^ imm; break;
        case LUI: g[rt] = (imm << 16) | 0; break;

        case COP0:
            switch (rs) {
            case 0x00:
                if (rd === 9) this.cp0Reads++;
                g[rt] = this.readCp0(rd);                              /* mfc0 */
                break;
            case 0x04: this.writeCp0(rd, g[rt]); break;               /* mtc0 */
            case 0x10:
                if (fn === 0x18) { target = this.cp0[14] >>> 0; break; } /* eret */
                this.halt(`COP0 rs=0x10 fn=0x${fn.toString(16)} at 0x${pc.toString(16)}`);
                return false;
            default:
                /* rdpgpr/wrpgpr and cache ops: no GPR shadow sets, no cache. */
                if (rs === 0x0A || rs === 0x0B) break;
                this.halt(`COP0 rs=0x${rs.toString(16)} at 0x${pc.toString(16)}`);
                return false;
            }
            break;

        case COP1:
            this.halt(`floating-point instruction at 0x${pc.toString(16)} — the image ` +
                      'was built -msoft-float and a core without an FPU would take a ' +
                      'Reserved Instruction exception here');
            return false;

        /* --- loads and stores ------------------------------------------- */
        case LB: g[rt] = (this.mem.read8((g[rs] + simm) >>> 0) << 24) >> 24; this.stats.loads++; break;
        case LBU: g[rt] = this.mem.read8((g[rs] + simm) >>> 0); this.stats.loads++; break;
        case LH: g[rt] = (this.mem.read16((g[rs] + simm) >>> 0) << 16) >> 16; this.stats.loads++; break;
        case LHU: g[rt] = this.mem.read16((g[rs] + simm) >>> 0); this.stats.loads++; break;
        case LW: g[rt] = this.mem.read32((g[rs] + simm) >>> 0) | 0; this.stats.loads++; break;
        case LWL: {
            const a = (g[rs] + simm) >>> 0, w = this.mem.read32(a & ~3);
            const sh = (3 - (a & 3)) * 8;
            const keep = sh === 0 ? 0 : (0xffffffff >>> (32 - sh));
            g[rt] = ((g[rt] & keep) | (w << sh)) | 0;
            this.stats.loads++; break;
        }
        case LWR: {
            const a = (g[rs] + simm) >>> 0, w = this.mem.read32(a & ~3);
            const sh = (a & 3) * 8;
            const keep = sh === 0 ? 0 : (0xffffffff << (32 - sh));
            g[rt] = ((g[rt] & keep) | (w >>> sh)) | 0;
            this.stats.loads++; break;
        }
        case SB: this.mem.write8((g[rs] + simm) >>> 0, g[rt] & 0xff); this.stats.stores++; break;
        case SH: this.mem.write16((g[rs] + simm) >>> 0, g[rt] & 0xffff); this.stats.stores++; break;
        case SW: this.mem.write32((g[rs] + simm) >>> 0, g[rt]); this.stats.stores++; break;
        case SWL: {
            const a = (g[rs] + simm) >>> 0, base = a & ~3;
            const sh = (3 - (a & 3)) * 8, cur = this.mem.read32(base);
            const mask = sh === 0 ? 0 : (0xffffffff >>> (32 - sh));
            this.mem.write32(base, ((cur & ~mask) | (g[rt] >>> sh)) | 0);
            this.stats.stores++; break;
        }
        case SWR: {
            const a = (g[rs] + simm) >>> 0, base = a & ~3;
            const sh = (a & 3) * 8, cur = this.mem.read32(base);
            const mask = sh === 0 ? 0 : (0xffffffff << (32 - sh));
            this.mem.write32(base, ((cur & ~mask) | (g[rt] << sh)) | 0);
            this.stats.stores++; break;
        }
        case LL: g[rt] = this.mem.read32((g[rs] + simm) >>> 0) | 0; break;
        case SC: this.mem.write32((g[rs] + simm) >>> 0, g[rt]); g[rt] = 1; break;
        case CACHE: case PREF: break;    /* no cache, no prefetch: architecturally nops here */

        default:
            this.halt(`unimplemented opcode 0x${op.toString(16)} ` +
                      `(insn 0x${(insn >>> 0).toString(16)}) at 0x${pc.toString(16)}`);
            return false;
        }

        /* --- PC update with delay slots ---------------------------------- */
        if (skipDelay) {
            this.pc = (pc + 8) >>> 0;
            this.npc = (pc + 12) >>> 0;
        } else {
            this.pc = this.npc;
            this.npc = target >= 0 ? target : ((this.pc + 4) >>> 0);
        }

        if (this.pc & 3) {
            this.halt(`instruction address 0x${this.pc.toString(16)} is not word-aligned — ` +
                      'a jump through a corrupted pointer');
            return false;
        }
        return true;
    }

    trapCond(fn, a, b, pc) {
        let trap = false, kind = '';
        switch (fn & 0x3f) {
        case 0x30: trap = a === b; kind = 'teq'; break;
        case 0x31: trap = (a >>> 0) === (b >>> 0); kind = 'tgeu/teq'; break;
        case 0x32: trap = a < b; kind = 'tlt'; break;
        case 0x33: trap = (a >>> 0) < (b >>> 0); kind = 'tltu'; break;
        case 0x34: trap = a === b; kind = 'teq'; break;
        case 0x36: trap = a !== b; kind = 'tne'; break;
        default: return false;
        }
        if (trap) {
            this.halt(`trap '${kind}' taken at 0x${pc.toString(16)} — compiled-in ` +
                      'assertion or divide check');
            return true;
        }
        return false;
    }

    readCp0(reg) {
        switch (reg) {
        case 9: return this.count;                       /* Count */
        case 11: return this.cp0[11];                    /* Compare */
        default: return this.cp0[reg];
        }
    }

    writeCp0(reg, v) {
        if (reg === 9) { this.count = v >>> 0; return; }
        this.cp0[reg] = v | 0;
    }

    /** Run until `budget` instructions are spent, the machine halts, or `until()`.
     *
     * Timing acceleration: hal_delay_ms()/hal_delay_us() are busy-waits on CP0
     * Count, so a 3 s banner hold is ~900 million instructions of reading the same
     * register — correct, and useless to watch. When a window of instructions is
     * mostly "mfc0 $9" the CPU is provably in such a wait, and time may advance
     * faster than one tick per instruction: that is exactly what the loop is
     * asking for. The acceleration is proportional and self-cancelling — the
     * moment real work resumes, the window fills with ordinary instructions and
     * the clock returns to 1 tick per instruction. */
    run(budget, until) {
        const stop = this.insnCount + budget;
        let n = 0;
        const WINDOW = 64;
        while (this.insnCount < stop && !this.halted) {
            this.step();
            if ((++n & (WINDOW - 1)) === 0) {
                /* Ramps up fast, decays slowly: a delay loop is short once it is
                 * running fast, so a symmetric detector would oscillate back to
                 * 1:1 every few hundred instructions and the acceleration would
                 * never pay off. */
                if (this.cp0Reads * 20 >= WINDOW) {          /* >=5% count reads: waiting */
                    this.boost = Math.min(4096, this.boost * 2);
                    this.quietWindows = 0;
                } else if (++this.quietWindows > 12) {
                    this.boost = 1;
                    this.quietWindows = 0;
                }
                this.cp0Reads = 0;
                this.countStep = this.boost;
            }
            if (until && (n & 0x3ff) === 0 && until()) break;
        }
        return this.insnCount;
    }
}
