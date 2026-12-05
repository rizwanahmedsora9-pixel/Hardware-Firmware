#!/usr/bin/env node
/* Headless boot of the firmware image — the smoke test behind the simulator.
 *
 *   node sim/run.mjs                                boot, press MENU, save PNG
 *   node sim/run.mjs --keys 09,40,44,45             MENU, UP, OK, EXIT
 *   node sim/run.mjs --png build/sim-screen.png     final screenshot path
 *   node sim/run.mjs --shot-dir build/shots         PNG after boot & every key
 *   node sim/run.mjs --expect-led MENU              assert CH455 text at end
 *   node sim/run.mjs --nec --keys 09                use NEC GPIO fallback path
 *   node sim/run.mjs --settle 60                    max M instructions per key
 *
 * Exit codes: 0 OK, 1 CPU fault, 2 missing image, 3 never drew / never booted,
 * 4 an injected key was never consumed by the firmware, 5 LED mismatch.
 *
 * Key scancodes follow drivers/driver_ir.c (verified: 0x09 MENU, 0x40 UP,
 * 0x19 DOWN, 0x44 OK, 0x45 EXIT; remaining handset keys are starting hypotheses).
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
const shotDir = opt('--shot-dir', '');
const splashPng = opt('--splash-png', '');
const splashFrame = Number(opt('--splash-frame', 7));
const expectLed = opt('--expect-led', '');
const useNec = args.includes('--nec');
const keys = (opt('--keys', '09') || '').split(',').filter(Boolean).map((k) => parseInt(k, 16));
const settleM = Number(opt('--settle', 60));
const quiet = args.includes('--quiet');
const ENTRY = 0x80000200;

if (!fs.existsSync(imagePath)) {
    console.error(`no image at ${imagePath} — build it first (make llvm)`);
    process.exit(2);
}

const image = fs.readFileSync(imagePath);

/* A 36-byte ALIFW01 header means someone handed us the upgrade container instead
 * of the raw payload. Say so, and run it anyway -- the header is not code, and
 * silently executing it produces a fault nobody can interpret. */
let payload = image;
if (image.length > 36 && image.subarray(0, 7).toString('latin1') === 'ALIFW01') {
    const len = image.readUInt32LE(12);
    console.error(`note: ${imagePath} is an ALIFW01 upgrade container, not raw maincode;` +
                  ` skipping its 36-byte header (payload ${len} bytes)`);
    payload = image.subarray(36, 36 + len);
}

const machine = new Machine();
machine.loadImage(payload, ENTRY);
if (!quiet) machine.onUart = (ch) => process.stdout.write(ch);

const cpu = new Cpu(machine);
cpu.reset(ENTRY);

const log = (...a) => { if (!quiet) console.log(...a); };
/* CP0 Count runs at half the 594 MHz core clock (drivers/hal_ali3510c.c). */
const millis = () => Math.floor(cpu.count / 297000);

function saveShot(path) {
    fs.mkdirSync(path.replace(/\/[^/]*$/, '') || '.', { recursive: true });
    fs.writeFileSync(path, encodePng(machine.framebuffer(), 720, 576));
}

if (splashPng) {
    machine.onFrame = (n) => { if (n === splashFrame) saveShot(splashPng); };
}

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
    `firmware time ${millis()} ms, LED "${machine.ledText()}"`);

if (shotDir && booted) saveShot(`${shotDir}/00-boot-tv.png`);

let missedKey = false;
for (let idx = 0; idx < keys.length; idx++) {
    const k = keys[idx];
    const before = machine.osdFrames;
    const hex = k.toString(16).toUpperCase().padStart(2, '0');
    const marker = `[key] scancode 0x${hex}`;
    const logStart = machine.consoleText.length;
    if (useNec) machine.queueNecFrame(k);
    else machine.queueKey(k);

    const t0 = cpu.insnCount;
    let consumed = false;
    let consumedInsn = 0;
    /* cpu.run checks `until` every 1024 instructions. Wait for the firmware to
     * log this key AND finish the redraw it triggered (full-screen ARGB1555
     * redraws take ~12M emulated instructions). Non-drawing keys stop after a
     * bounded post-dispatch grace once the FIFO is empty. */
    cpu.run(settleM * 1_000_000, () => {
        if (!consumed && machine.consoleText.slice(logStart).includes(marker)) {
            consumed = true;
            consumedInsn = cpu.insnCount;
        }
        if (!consumed) return false;
        if (machine.osdFrames > before && cpu.insnCount - consumedInsn >= 4096) return true;
        return machine.ir.fifo.length === 0 && cpu.insnCount - consumedInsn >= 40_000_000;
    });
    if (!consumed) missedKey = true;
    log(`key 0x${hex}: ${consumed ? 'consumed' : 'NOT CONSUMED'}, ` +
        `${((cpu.insnCount - t0) / 1e6).toFixed(0)}M insns, ` +
        `OSD frames ${before} -> ${machine.osdFrames}, LED "${machine.ledText()}"`);
    if (shotDir) saveShot(`${shotDir}/${String(idx + 1).padStart(2, '0')}-key-${hex}.png`);
}

/* Optional extra run after the last key (e.g. let a blind scan advance a few
 * transponders before taking the final screenshot). */
const postInsns = Number(opt('--post-insns', 0));
if (postInsns > 0 && !cpu.halted) {
    cpu.run(postInsns);
    /* Finish any redraw already in flight so we never dump a half-drawn frame. */
    const f = machine.osdFrames;
    cpu.run(80_000_000, () => machine.osdFrames > f);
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

if (pngPath) saveShot(pngPath);

const ledText = machine.ledText();
const ledSeg = machine.ledSegments().map((s) => s.toString(16).padStart(2, '0')).join(' ');

log(`\n${'─'.repeat(70)}`);
log(`instructions   ${cpu.insnCount.toLocaleString('en-US')}`);
log(`OSD frames     ${machine.osdFrames}, ${opaque} of ${fb.length} pixels opaque` +
    (pngPath ? ` -> ${pngPath}` : ''));
log(`front LED      "${ledText}"  (segments ${ledSeg}, ${machine.ch455.writes} writes)`);
log(`LED history    ${machine.ch455.history.map((s) => `"${s}"`).join(' -> ')}`);
log(`UART bytes     ${machine.consoleText.length}`);
log(`MMIO           ${machine.mmioReads} reads, ${machine.mmioWrites} writes`);
const unknown = [...machine.unknown.entries()].slice(0, 6)
    .map(([a, n]) => `0x${a.toString(16)}×${n}`);
if (unknown.length) log(`unmodelled     ${unknown.join(' ')}`);

if (!booted || machine.osdFrames === 0) process.exit(3);
if (missedKey) process.exit(4);
/* On 7-segment displays 'O' and '0' share 0x3F and 'S' and '5' share 0x6D. */
if (expectLed) {
    const norm = (s) => s.toUpperCase().replace(/O/g, '0').replace(/S/g, '5').trim();
    if (norm(ledText) !== norm(expectLed)) {
        log(`LED MISMATCH: expected "${expectLed}", got "${ledText}"`);
        process.exit(5);
    }
}
process.exit(0);
