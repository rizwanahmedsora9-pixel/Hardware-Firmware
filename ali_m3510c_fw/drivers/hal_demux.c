#include "drivers/hal_demux.h"
#include "drivers/hal_ali3510c.h"
#include "os/libc_min.h"

#define RING_BYTES      (64u * 1024u)
#define RING_MASK       (RING_BYTES - 1u)
#define DEMUX_CTRL_RUN  0x01u

static uint8_t s_ring[RING_BYTES] __attribute__((section(".dma_buffers"), aligned(32)));
static uint32_t s_rd, s_wr;
static demux_slot_t s_slots[DEMUX_PID_SLOTS];
static uint32_t s_seen, s_dropped;
static uint8_t s_synced;

int demux_init(void)
{
    memset(s_slots, 0, sizeof s_slots);
    s_rd = s_wr = 0;
    s_seen = s_dropped = 0;
    s_synced = 0;
    for (int i = 0; i < DEMUX_PID_SLOTS; i++) REG32(DEMUX_SLOT_EN(i)) = 0;
    REG32(DEMUX_CTRL) = DEMUX_CTRL_RUN;
    return 0;
}

int demux_open(uint16_t pid, demux_pkt_cb pkt_cb, demux_sec_cb sec_cb, void *ctx)
{
    if (pid == 0x1FFFu) return -1;                 /* null PID is not filterable */
    if (!pkt_cb && !sec_cb) return -1;

    for (int i = 0; i < DEMUX_PID_SLOTS; i++) {
        if (s_slots[i].used && s_slots[i].pid == pid) {
            s_slots[i].pkt_cb = pkt_cb;
            s_slots[i].sec_cb = sec_cb;
            s_slots[i].is_psi = sec_cb ? 1 : 0;
            s_slots[i].ctx = ctx;
            return i;
        }
    }
    for (int i = 0; i < DEMUX_PID_SLOTS; i++) {
        if (s_slots[i].used) continue;
        memset(&s_slots[i], 0, sizeof s_slots[i]);
        s_slots[i].pid = pid;
        s_slots[i].used = 1;
        s_slots[i].is_psi = sec_cb ? 1 : 0;
        s_slots[i].pkt_cb = pkt_cb;
        s_slots[i].sec_cb = sec_cb;
        s_slots[i].ctx = ctx;
        REG32(DEMUX_SLOT_PID(i)) = pid;
        REG32(DEMUX_SLOT_EN(i)) = 1;
        return i;
    }
    return -2;                                     /* no free slot */
}

int demux_close(uint16_t pid)
{
    for (int i = 0; i < DEMUX_PID_SLOTS; i++) {
        if (s_slots[i].used && s_slots[i].pid == pid) {
            REG32(DEMUX_SLOT_EN(i)) = 0;
            memset(&s_slots[i], 0, sizeof s_slots[i]);
            return 0;
        }
    }
    return -1;
}

void demux_close_all(void)
{
    for (int i = 0; i < DEMUX_PID_SLOTS; i++) {
        REG32(DEMUX_SLOT_EN(i)) = 0;
        memset(&s_slots[i], 0, sizeof s_slots[i]);
    }
}

const demux_slot_t *demux_slot(int idx)
{
    if (idx < 0 || idx >= DEMUX_PID_SLOTS || !s_slots[idx].used) return 0;
    return &s_slots[idx];
}

uint32_t demux_packets_seen(void)    { return s_seen; }
uint32_t demux_packets_dropped(void) { return s_dropped; }

/* --- PSI reassembly ------------------------------------------------------ */

static void deliver_section(demux_slot_t *sl, const uint8_t *sec, uint16_t len)
{
    if (!sl->sec_cb || len < 3) return;
    /* PSI sections carry an MPEG-2 CRC32 (not the IEEE one) over the whole
     * section; a bad one is a transmission error, not data, so drop it. */
    if (crc32_mpeg2(sec, len) != 0) return;
    sl->sec_cb(sl->pid, sec[0], sec, len, sl->ctx);
}

static void feed_psi(demux_slot_t *sl, const uint8_t *payload, uint16_t len, uint8_t pusi)
{
    uint16_t off = 0;

    if (pusi) {
        if (len == 0) return;
        uint8_t ptr = payload[0];
        if ((uint16_t)(ptr + 1) >= len) return;
        off = (uint16_t)(ptr + 1);
        /* A new section starts here; anything half-assembled is stale. */
        sl->sec_len = 0;
        sl->sec_need = 0;
    }

    while (off < len) {
        if (sl->sec_len == 0) {
            if (payload[off] == 0xFFu) return;              /* stuffing */
            if ((uint16_t)(len - off) < 3) return;          /* wait for more */
            uint16_t need = (uint16_t)(3 + (((payload[off + 1] & 0x0Fu) << 8) | payload[off + 2]));
            if (need > PSI_SECTION_MAX) return;             /* malformed */
            sl->sec_need = need;
        }
        uint16_t room = (uint16_t)(sl->sec_need - sl->sec_len);
        uint16_t avail = (uint16_t)(len - off);
        uint16_t take = (room < avail) ? room : avail;
        memcpy(sl->sect_buf + sl->sec_len, payload + off, take);
        sl->sec_len = (uint16_t)(sl->sec_len + take);
        off = (uint16_t)(off + take);

        if (sl->sec_len >= sl->sec_need && sl->sec_need) {
            deliver_section(sl, sl->sect_buf, sl->sec_need);
            sl->sec_len = 0;
            sl->sec_need = 0;
        }
    }
}

static void dispatch_packet(const uint8_t *pkt)
{
    if (pkt[0] != TS_SYNC_BYTE) { s_dropped++; return; }
    uint16_t pid = (uint16_t)(((pkt[1] & 0x1Fu) << 8) | pkt[2]);
    uint8_t  pusi = (pkt[1] & 0x40u) ? 1u : 0u;
    uint8_t  afc  = (uint8_t)((pkt[3] >> 4) & 0x03u);
    uint8_t  cc   = (uint8_t)(pkt[3] & 0x0Fu);
    s_seen++;

    for (int i = 0; i < DEMUX_PID_SLOTS; i++) {
        demux_slot_t *sl = &s_slots[i];
        if (!sl->used || sl->pid != pid) continue;

        if (sl->cc_valid && cc != (uint8_t)((sl->cc_expected + 1u) & 0x0Fu)) {
            /* Discontinuity: drop partial section, do not splice garbage. */
            sl->sec_len = 0;
            sl->sec_need = 0;
            s_dropped++;
        }
        sl->cc_expected = cc;
        sl->cc_valid = 1;

        if (afc & 0x02u) {                       /* adaptation field present */
            uint8_t af_len = pkt[4];
            if (af_len > 183) continue;
            if (!(afc & 0x01u)) continue;        /* no payload */
            uint16_t poff = (uint16_t)(5 + af_len);
            if (poff >= TS_PACKET_SIZE) continue;
            if (sl->pkt_cb) sl->pkt_cb(pid, pkt, sl->ctx);
            if (sl->is_psi) feed_psi(sl, pkt + poff, (uint16_t)(TS_PACKET_SIZE - poff), pusi);
        } else {
            if (sl->pkt_cb) sl->pkt_cb(pid, pkt, sl->ctx);
            if (sl->is_psi) feed_psi(sl, pkt + 4, TS_PACKET_SIZE - 4, pusi);
        }
        break;
    }
}

static void ring_put(const uint8_t *src, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        s_ring[s_wr & RING_MASK] = src[i];
        s_wr++;
    }
    if (s_wr - s_rd > RING_BYTES) {           /* overrun: move the reader */
        s_dropped += (s_wr - s_rd - RING_BYTES) / TS_PACKET_SIZE;
        s_rd = s_wr - RING_BYTES;
        s_synced = 0;
    }
}

static void ring_drain(void)
{
    /* Re-sync on 0x47, then hand whole packets to the dispatcher. */
    while (s_wr - s_rd >= TS_PACKET_SIZE) {
        if (!s_synced) {
            if (s_ring[s_rd & RING_MASK] != TS_SYNC_BYTE) {
                s_rd++; s_dropped++;
                continue;
            }
            s_synced = 1;
        }
        uint8_t pkt[TS_PACKET_SIZE];
        for (uint32_t i = 0; i < TS_PACKET_SIZE; i++) pkt[i] = s_ring[(s_rd + i) & RING_MASK];
        /* If the next packet does not start on a sync byte, this one is not a
         * real packet boundary either — slide one byte and look again. */
        if (pkt[0] != TS_SYNC_BYTE || (s_wr - s_rd >= 2 * TS_PACKET_SIZE &&
                                       s_ring[(s_rd + TS_PACKET_SIZE) & RING_MASK] != TS_SYNC_BYTE)) {
            s_rd++; s_dropped++; s_synced = 0;
            continue;
        }
        s_rd += TS_PACKET_SIZE;
        dispatch_packet(pkt);
    }
}

void demux_poll(void)
{
    uint32_t level = REG32(DEMUX_FIFO_LEVEL);
    if (level != 0 && level != 0xFFFFFFFFu) {
        if (level > RING_BYTES / 4u) level = RING_BYTES / 4u;
        for (uint32_t i = 0; i < level; i++) {
            uint32_t w = REG32(DEMUX_FIFO_DATA);
            uint8_t b[4] = { (uint8_t)w, (uint8_t)(w >> 8), (uint8_t)(w >> 16), (uint8_t)(w >> 24) };
            ring_put(b, 4);
        }
    }
    ring_drain();
}

int demux_push(const uint8_t *data, uint32_t len)
{
    if (!data || !len) return -1;
    ring_put(data, len);
    ring_drain();
    return 0;
}
