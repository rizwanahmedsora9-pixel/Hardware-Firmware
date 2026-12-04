/* Minimal PNG writer (RGB, 8 bit) — no dependencies, because the simulator must
 * run from a bare checkout. Node only: the browser draws to a canvas instead. */
import zlib from 'node:zlib';

const CRC_TABLE = (() => {
    const t = new Int32Array(256);
    for (let n = 0; n < 256; n++) {
        let c = n;
        for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
        t[n] = c;
    }
    return t;
})();

function crc32(buf) {
    let c = -1;
    for (let i = 0; i < buf.length; i++) c = CRC_TABLE[(c ^ buf[i]) & 0xff] ^ (c >>> 8);
    return (c ^ -1) >>> 0;
}

function chunk(type, data) {
    const len = Buffer.alloc(4);
    len.writeUInt32BE(data.length);
    const body = Buffer.concat([Buffer.from(type, 'latin1'), data]);
    const crc = Buffer.alloc(4);
    crc.writeUInt32BE(crc32(body));
    return Buffer.concat([len, body, crc]);
}

/** framebuffer: Uint16Array of ARGB1555 pixels, w*h entries. */
export function encodePng(framebuffer, w, h) {
    const raw = Buffer.alloc((w * 3 + 1) * h);
    let p = 0;
    for (let y = 0; y < h; y++) {
        raw[p++] = 0;                                   /* filter: none */
        for (let x = 0; x < w; x++) {
            const c = framebuffer[y * w + x];
            /* ARGB1555, bit 15 = opaque. Transparent pixels become the dark
             * backdrop the OSD would be composited over. */
            if (!(c & 0x8000)) { raw[p++] = 0x10; raw[p++] = 0x18; raw[p++] = 0x20; continue; }
            raw[p++] = ((c >> 10) & 0x1f) << 3;
            raw[p++] = ((c >> 5) & 0x1f) << 3;
            raw[p++] = (c & 0x1f) << 3;
        }
    }

    const ihdr = Buffer.alloc(13);
    ihdr.writeUInt32BE(w, 0);
    ihdr.writeUInt32BE(h, 4);
    ihdr[8] = 8;        /* bit depth */
    ihdr[9] = 2;        /* colour type: truecolour */

    return Buffer.concat([
        Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]),
        chunk('IHDR', ihdr),
        chunk('IDAT', zlib.deflateSync(raw, { level: 9 })),
        chunk('IEND', Buffer.alloc(0)),
    ]);
}
