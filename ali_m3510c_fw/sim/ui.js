/* Browser front end: run the firmware image, show its OSD and its console.
 *
 * The interesting part is that there is no firmware-specific cheating here: the
 * page loads the same flat binary the flasher writes, the same simulator boots it
 * at 0x80000200, and the picture on the canvas is the 720x576 ARGB1555 buffer the
 * firmware built at 0x81C00000. Press a remote key and its scancode is pushed
 * into the emulated IR FIFO at 0xB8080004/8; the firmware turns it into a menu.
 */
import { Cpu } from './cpu.js';
import { Machine } from './machine.js';

const $ = (id) => document.getElementById(id);
const canvas = $('osd');
const ctx = canvas.getContext('2d', { alpha: false });
const img = ctx.createImageData(720, 576);
const W = 720, H = 576;
const ENTRY = 0x80000200;

let machine, cpu;
let running = true;
let useNec = false;
let budget = 8_000_000;          // instructions per animation frame
let lastFrameStats = { insns: 0, t: performance.now() };

/* 7-segment SVG polygons (a..g + dp) inside a 36x44 digit cell. */
const SEG_POLYS = [
    '6,3 26,3 23,6 9,6',            // a (bit 0)
    '27,5 30,8 30,19 27,21 24,18 24,8',   // b (bit 1)
    '27,23 30,25 30,36 27,39 24,36 24,26',// c (bit 2)
    '6,39 26,39 23,42 9,42',        // d (bit 3)
    '5,23 8,26 8,36 5,39 2,36 2,25',// e (bit 4)
    '5,5 8,8 8,18 5,21 2,18 2,8',   // f (bit 5)
    '7,20 25,20 27,21.5 25,23 7,23 5,21.5', // g (bit 6)
];
const ledSvg = $('ledsvg');
for (let d = 0; d < 4; d++) {
    const g = document.createElementNS('http://www.w3.org/2000/svg', 'g');
    g.setAttribute('transform', `translate(${d * 41 + 2}, 1) skewX(-4)`);
    for (let s = 0; s < 7; s++) {
        const p = document.createElementNS('http://www.w3.org/2000/svg', 'polygon');
        p.setAttribute('points', SEG_POLYS[s]);
        p.setAttribute('id', `seg-${d}-${s}`);
        p.setAttribute('fill', '#2a1208');
        g.appendChild(p);
    }
    const dp = document.createElementNS('http://www.w3.org/2000/svg', 'circle');
    dp.setAttribute('cx', '33'); dp.setAttribute('cy', '39'); dp.setAttribute('r', '2.4');
    dp.setAttribute('id', `seg-${d}-7`);
    dp.setAttribute('fill', '#2a1208');
    g.appendChild(dp);
    ledSvg.appendChild(g);
}

function paintLed() {
    if (!machine) return;
    const segs = machine.ledSegments();
    for (let d = 0; d < 4; d++) {
        for (let s = 0; s < 8; s++) {
            const on = (segs[d] >>> s) & 1;
            $(`seg-${d}-${s}`).setAttribute('fill', on ? '#ff9d2e' : '#24130a');
        }
    }
    $('ledtext').textContent = machine.ledText();
    $('ledseg').textContent = segs.map((s) => s.toString(16).padStart(2, '0')).join(' ');
}

function sendKey(cmd) {
    if (!machine) return;
    if (useNec) machine.queueNecFrame(cmd);
    else machine.queueKey(cmd);
}

const consoleEl = $('console');
function appendConsole(text) {
    const atBottom = consoleEl.scrollTop + consoleEl.clientHeight >= consoleEl.scrollHeight - 24;
    const span = document.createElement('span');
    span.textContent = text;
    consoleEl.appendChild(span);
    while (consoleEl.textContent.length > 20000) {
        consoleEl.firstChild.remove();
    }
    if (atBottom) consoleEl.scrollTop = consoleEl.scrollHeight;
}

function setState(text, cls) {
    const el = $('state');
    el.textContent = text;
    el.className = 'pill ' + (cls || '');
}

async function boot() {
    setState('loading image', '');
    let bytes;
    try {
        const res = await fetch('../build/llvm/ali_m3510c_fw.bin', { cache: 'no-store' });
        if (!res.ok) throw new Error(`HTTP ${res.status}`);
        bytes = new Uint8Array(await res.arrayBuffer());
    } catch (err) {
        setState('no image', 'dead');
        appendConsole(`cannot load ../build/llvm/ali_m3510c_fw.bin (${err.message})\n` +
                      `run "make llvm" in ali_m3510c_fw/ and reload.\n`);
        return;
    }

    machine = new Machine();
    machine.loadImage(bytes, ENTRY);
    machine.onUart = (ch) => appendConsole(ch);
    cpu = new Cpu(machine);
    cpu.reset(ENTRY);

    $('imgsub').textContent = `MIPS32r2 · little-endian · ${(bytes.length / 1024).toFixed(1)} KiB image · no vendor code`;
    appendConsole(`--- ${bytes.length} byte image at 0x${ENTRY.toString(16)}, ` +
                  `32 MiB DRAM, 4 MiB SPI NOR ---\n`);
    setState('running', 'live');
    paintFrame(true);
    requestAnimationFrame(loop);
}

/* Draw the framebuffer. ARGB1555: bit 15 = opaque, transparent shows the
 * "video" gradient behind the canvas. */
function paintFrame(force) {
    if (!force && !machine.osdDirty) return;
    const fb = machine.framebuffer();
    const d = img.data;
    for (let i = 0, p = 0; i < fb.length; i++, p += 4) {
        const c = fb[i];
        if (c & 0x8000) {
            const r = (c >> 10) & 0x1f, g = (c >> 5) & 0x1f, b = c & 0x1f;
            d[p] = (r << 3) | (r >> 2);
            d[p + 1] = (g << 3) | (g >> 2);
            d[p + 2] = (b << 3) | (b >> 2);
            d[p + 3] = 255;
        } else {
            d[p] = 8; d[p + 1] = 12; d[p + 2] = 18;
            d[p + 3] = 0;
        }
    }
    ctx.putImageData(img, 0, 0);
    machine.osdDirty = false;
}

function updateStats() {
    const now = performance.now();
    const dt = now - lastFrameStats.t;
    if (dt > 400) {
        const mips = (cpu.insnCount - lastFrameStats.insns) / dt / 1000;
        $('mips').textContent = `${mips.toFixed(1)} M/s`;
        lastFrameStats = { insns: cpu.insnCount, t: now };
    }
    $('pc').textContent = '0x' + (cpu.pc >>> 0).toString(16).padStart(8, '0');
    $('insns').textContent = cpu.insnCount.toLocaleString('en-US');
    /* CP0 Count runs at half the 594 MHz core clock; the firmware divides it the
     * same way. Computed from the core rather than read out of the firmware's
     * data section, which would break the moment the image changes. */
    $('ftime').textContent = `${Math.floor(cpu.count / 297000)} ms`;
    $('frames').textContent = machine.osdFrames;
    $('mmio').textContent = `${machine.mmioReads} r / ${machine.mmioWrites} w`;
    paintLed();
}

function loop() {
    if (running && cpu && !cpu.halted) {
        cpu.run(budget);
        if (cpu.halted) {
            setState('halted', 'dead');
            appendConsole(`\nHALTED: ${cpu.haltReason}\n`);
        }
    }
    paintFrame(false);
    updateStats();
    requestAnimationFrame(loop);
}

/* --- controls -------------------------------------------------------- */

$('run').onclick = () => {
    running = !running;
    $('run').textContent = running ? 'Pause' : 'Run';
    $('run').classList.toggle('primary', running);
    if (running) setState('running', 'live');
    else setState('paused', '');
};

$('step').onclick = () => {
    if (!cpu || cpu.halted) return;
    running = false;
    $('run').textContent = 'Run';
    $('run').classList.remove('primary');
    setState('paused', '');
    cpu.run(2_000_000);
    paintFrame(true);
    updateStats();
};

$('reset').onclick = () => {
    appendConsole('\n--- reset ---\n');
    running = true;
    $('run').textContent = 'Pause';
    $('run').classList.add('primary');
    boot();
};

$('shot').onclick = () => {
    const a = document.createElement('a');
    a.download = `ali-m3510c-osd-${Date.now()}.png`;
    a.href = canvas.toDataURL('image/png');
    a.click();
};

$('speed').oninput = (e) => {
    budget = Number(e.target.value) * 1_000_000;
    $('speedlabel').textContent = `${e.target.value}M insn/frame`;
};

for (const btn of document.querySelectorAll('button[data-key]')) {
    btn.onclick = () => {
        if (!machine) return;
        const cmd = parseInt(btn.dataset.key, 16);
        sendKey(cmd);
        btn.classList.add('hit');
        setTimeout(() => btn.classList.remove('hit'), 160);
    };
}

/* Keyboard: arrows, Enter = OK, Escape/Backspace = EXIT, m/space = MENU. */
const KEYMAP = {
    ArrowUp: 0x40, ArrowDown: 0x19, ArrowLeft: 0x15, ArrowRight: 0x1c,
    Enter: 0x44, Escape: 0x45, Backspace: 0x45, ' ': 0x09, m: 0x09, M: 0x09, s: 0x1f,
};
addEventListener('keydown', (e) => {
    if (!machine) return;
    let cmd = KEYMAP[e.key];
    if (cmd === undefined && /^[0-9]$/.test(e.key)) {
        cmd = [0x16, 0x17, 0x14, 0x1d, 0x12, 0x13, 0x3e, 0x11, 0x20, 0x21][Number(e.key)];
    }
    if (cmd === undefined) return;
    e.preventDefault();
    sendKey(cmd);
    const btn = document.querySelector(`button[data-key="${cmd.toString(16).padStart(2, '0')}"]`);
    if (btn) { btn.classList.add('hit'); setTimeout(() => btn.classList.remove('hit'), 160); }
});

boot();
