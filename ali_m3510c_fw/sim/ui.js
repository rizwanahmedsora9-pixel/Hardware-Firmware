/* Browser front end: run the firmware image, show its OSD and its console.
 *
 * The interesting part is that there is no firmware-specific cheating here: the
 * page loads the same flat binary the flasher writes, the same simulator boots it
 * at 0x80000200, and the picture on the canvas is the 720x576 ARGB1555 buffer the
 * firmware built at 0x81C00000. Press a remote key and the NEC waveform is driven
 * onto the emulated IR pin; the firmware's own decoder turns it into a menu.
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
let budget = 4_000_000;          // instructions per animation frame
let lastFrameStats = { insns: 0, t: performance.now() };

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
            d[p] = ((c >> 10) & 0x1f) << 3;
            d[p + 1] = ((c >> 5) & 0x1f) << 3;
            d[p + 2] = (c & 0x1f) << 3;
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
        machine.queueNecFrame(cmd);
        btn.classList.add('hit');
        setTimeout(() => btn.classList.remove('hit'), 160);
    };
}

/* Keyboard: arrows, Enter, Escape, digits, m = menu. */
const KEYMAP = {
    ArrowUp: 0x40, ArrowDown: 0x41, ArrowLeft: 0x07, ArrowRight: 0x06,
    Enter: 0x44, Escape: 0x47, ' ': 0x46, m: 0x46, s: 0x1e,
};
addEventListener('keydown', (e) => {
    if (!machine) return;
    let cmd = KEYMAP[e.key];
    if (cmd === undefined && /^[0-9]$/.test(e.key)) {
        cmd = [0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x3e, 0x1f, 0x20, 0x21][Number(e.key)];
    }
    if (cmd === undefined) return;
    e.preventDefault();
    machine.queueNecFrame(cmd);
    const btn = document.querySelector(`button[data-key="${cmd.toString(16)}"]`);
    if (btn) { btn.classList.add('hit'); setTimeout(() => btn.classList.remove('hit'), 160); }
});

boot();
