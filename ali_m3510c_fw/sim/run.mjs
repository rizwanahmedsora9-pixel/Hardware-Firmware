#!/usr/bin/env node
/* Headless boot of the firmware image — the smoke test behind the simulator.
 *
 *   node sim/run.mjs                          boot, press MENU, save a screenshot
 *   node sim/run.mjs --keys 46,41,41,44       MENU, DOWN, DOWN, OK
 *   node sim/run.mjs --png screen.png         where to write the screenshot
 *   node sim/run.mjs --settle 300             extra million instructions per step
 *
 * Exit codes: 0 the image booted and drew to the OSD, 1 the CPU faulted, 2 no
 * image, 3 it ran but never committed a frame.
 *
 * Key codes are NEC commands from the F1F2 handset table in drivers/driver_ir.c
 * (0x46 = MENU, 0x41 = DOWN, 0x44 = OK, 0x1E = SAT ...).
 */
import fs from 'node:fs';
import { Cpu } from './cpu.js';
import { Machine } from './machine.js';
import { encodePng } from './png.js';

const args = process.argv.slice(2);
const opt = (name, dflt) => {
    const i = args.indexOf(name);
    return i >= 0 ? args[i + 1] : dflt;
};

const imagePath = opt('--image', 'build/llvm/ali_m3510c_fw.bin');
const pngPath = opt('--png', 'build/sim-screen.png');
const keys = (opt('--keys', '46') || '').split(',').filter(Boolean).map((k) => parseInt(k, 16));
const settleM = Number(opt('--settle', 120));
const quiet = args.includes('--quiet');
const ENTRY = 0x80000200;

if (!fs.existsSync(imagePath)) {
    console.error(`no image at ${imagePath} — build it first (make llvm)`);
    process.exit(2);
}

const image = fs.readFileSync(imagePath);
const machine = new Machine();
machine.loadImage(image, ENTRY);
if (!quiet) machine.onUart = (ch) => process.stdout.write(ch);

const cpu = new Cpu(machine);
cpu.reset(ENTRY);

const log = (...a) => { if (!quiet) console.log(...a); };
const millis = () => machine.read32(0x8000dec0) >>> 0;

/* Boot: run until the application says it is up, or the budget runs out. */
const BOOT_BUDGET = 4_000_000_000;
let booted = false;
for (let spent = 0; spent < BOOT_BUDGET && !cpu.halted && !booted; spent += 10_000_000) {
    cpu.run(10_000_000);
    booted = machine.consoleText.includes('init complete');
}

log(`\n${'─'.repeat(70)}`);
log(`boot: ${booted ? 'application reached its task loop' : 'did NOT finish booting'} ` +
    `after ${(cpu.insnCount / 1e6).toFixed(0)}M instructions, ` +
    `firmware time ${millis()} ms`);

for (const k of keys) {
    const before = machine.osdFrames;
    machine.queueNecFrame(k);
    const t0 = cpu.insnCount;
    for (let i = 0; i < settleM * 1_000_000 && !cpu.halted; i += 2_000_000) {
        cpu.run(2_000_000);
        if (machine.osdFrames > before && i > 8_000_000) break;
    }
    log(`key 0x${k.toString(16).padStart(2, '0')}: ` +
        `${((cpu.insnCount - t0) / 1e6).toFixed(0)}M instructions, ` +
        `OSD frames ${before} -> ${machine.osdFrames}`);
}

if (cpu.halted) {
    log(`\nHALTED: ${cpu.haltReason}`);
    log(`   pc 0x${cpu.haltPc.toString(16)}  ra 0x${(cpu.gpr[31] >>> 0).toString(16)}  ` +
        `sp 0x${(cpu.gpr[29] >>> 0).toString(16)}`);
    process.exit(1);
}

const fb = machine.framebuffer();
let opaque = 0;
for (let i = 0; i < fb.length; i++) if (fb[i] & 0x8000) opaque++;

let png = '';
if (pngPath) {
    fs.mkdirSync(pngPath.replace(/\/[^/]*$/, '') || '.', { recursive: true });
    fs.writeFileSync(pngPath, encodePng(fb, 720, 576));
    png = ` -> ${pngPath}`;
}

log(`\n${'─'.repeat(70)}`);
log(`instructions   ${cpu.insnCount.toLocaleString('en-US')}`);
log(`OSD frames     ${machine.osdFrames}, ${opaque} of ${fb.length} pixels opaque${png}`);
log(`UART bytes     ${machine.consoleText.length}`);
log(`MMIO           ${machine.mmioReads} reads, ${machine.mmioWrites} writes`);
const unknown = [...machine.unknown.entries()].slice(0, 6)
    .map(([a, n]) => `0x${a.toString(16)}×${n}`);
if (unknown.length) log(`unmodelled     ${unknown.join(' ')}`);

process.exit(booted && machine.osdFrames > 0 ? 0 : 3);
