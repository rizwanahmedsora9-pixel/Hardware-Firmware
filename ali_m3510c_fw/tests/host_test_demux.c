/* Hosted test for TS demux + PSI reassembly.
 *
 * The interesting case is a section longer than one packet: naive parsers either
 * drop the tail or splice it onto the next table. The PAT below is padded past
 * 183 bytes so it must span two TS packets. Also covered: CRC rejection and a
 * continuity-counter break in the middle of a section. */
#include "drivers/hal_demux.h"
#include "drivers/hal_ali3510c.h"
#include "os/libc_min.h"

static int g_fail;
#define CHECK(c) do { if (!(c)) { hal_printf("FAIL %d %s\n", __LINE__, #c); g_fail++; } } while (0)

static uint8_t  g_sec[PSI_SECTION_MAX];
static uint16_t g_sec_len;
static uint8_t  g_tid;
static uint16_t g_prog[8], g_pmt[8];
static int      g_n;
static uint32_t g_sections;

static void on_section(uint16_t pid, uint8_t tid, const uint8_t *sec, uint16_t len, void *ctx)
{
    (void)pid; (void)ctx;
    g_tid = tid;
    g_sections++;
    g_n = 0;
    for (uint16_t i = 8; i + 4 <= (uint16_t)(len - 4) && g_n < 8; i += 4) {
        g_prog[g_n] = (uint16_t)((sec[i] << 8) | sec[i + 1]);
        g_pmt[g_n]  = (uint16_t)(((sec[i + 2] & 0x1Fu) << 8) | sec[i + 3]);
        g_n++;
    }
}

/* PAT with `nprog` entries; everything past the entries is 0x00 filler that is
 * still inside section_length, which is legal and is what forces the split. */
static void build_pat(int nprog, int pad, int corrupt_crc)
{
    uint16_t body = (uint16_t)(5 + 4 * nprog + pad + 4);
    g_sec[0] = 0x00;
    g_sec[1] = (uint8_t)(0xB0u | ((body >> 8) & 0x0Fu));
    g_sec[2] = (uint8_t)(body & 0xFFu);
    g_sec[3] = 0x00; g_sec[4] = 0x01;
    g_sec[5] = 0xC1;
    g_sec[6] = 0x00; g_sec[7] = 0x00;
    for (int i = 0; i < nprog; i++) {
        g_sec[8 + 4 * i]      = (uint8_t)((i + 1) >> 8);
        g_sec[9 + 4 * i]      = (uint8_t)((i + 1) & 0xFF);
        g_sec[10 + 4 * i]     = (uint8_t)(0xE0u | (((0x100 + i) >> 8) & 0x1Fu));
        g_sec[11 + 4 * i]     = (uint8_t)((0x100 + i) & 0xFF);
    }
    for (int i = 0; i < pad; i++) g_sec[8 + 4 * nprog + i] = 0x00;
    g_sec_len = (uint16_t)(3 + body);
    uint32_t crc = crc32_mpeg2(g_sec, (size_t)(g_sec_len - 4));
    if (corrupt_crc) crc ^= 1u;
    g_sec[g_sec_len - 4] = (uint8_t)(crc >> 24);
    g_sec[g_sec_len - 3] = (uint8_t)(crc >> 16);
    g_sec[g_sec_len - 2] = (uint8_t)(crc >> 8);
    g_sec[g_sec_len - 1] = (uint8_t)crc;
}

static uint32_t to_ts(uint8_t *out, const uint8_t *sec, uint16_t len, uint8_t cc0)
{
    uint32_t total = 0;
    uint16_t pos = 0;
    uint8_t cc = cc0;
    int first = 1;
    while (pos < len) {
        uint8_t *p = out + total;
        memset(p, 0xFF, TS_PACKET_SIZE);
        p[0] = TS_SYNC_BYTE;
        p[1] = (uint8_t)(first ? 0x40 : 0x00);
        p[2] = 0x00;                                        /* PID 0 */
        p[3] = (uint8_t)(0x10u | (cc & 0x0Fu));
        cc++;
        uint16_t hdr = (uint16_t)(4 + (first ? 1 : 0));
        if (first) p[4] = 0x00;                             /* pointer_field */
        uint16_t take = (uint16_t)(len - pos);
        if (take > (uint16_t)(TS_PACKET_SIZE - hdr)) take = (uint16_t)(TS_PACKET_SIZE - hdr);
        memcpy(p + hdr, sec + pos, take);
        pos = (uint16_t)(pos + take);
        total += TS_PACKET_SIZE;
        first = 0;
    }
    return total;
}

int main(void)
{
    static uint8_t ts[8 * TS_PACKET_SIZE];

    demux_init();
    CHECK(demux_open(0, 0, on_section, 0) == 0);

    /* 1. one-packet PAT */
    build_pat(3, 0, 0);
    CHECK(g_sec_len < 183);
    CHECK(to_ts(ts, g_sec, g_sec_len, 0) == TS_PACKET_SIZE);
    CHECK(demux_push(ts, TS_PACKET_SIZE) == 0);
    CHECK(g_sections == 1);
    CHECK(g_tid == 0x00);
    CHECK(g_n == 3);
    CHECK(g_prog[2] == 3 && g_pmt[2] == 0x0102);

    /* 2. 48 programs => the section is longer than one packet, so it must be
     *    reassembled across the boundary (filler bytes would be indistinguishable
     *    from program entries, and real tables never pad). */
    g_sections = 0;
    build_pat(48, 0, 0);
    CHECK(g_sec_len > 183);
    uint32_t n = to_ts(ts, g_sec, g_sec_len, 1);
    CHECK(n == 2 * TS_PACKET_SIZE);
    CHECK(demux_push(ts, n) == 0);
    CHECK(g_sections == 1);
    CHECK(g_n == 8);                       /* test parser keeps the first 8 */
    CHECK(g_prog[0] == 1 && g_pmt[0] == 0x0100);
    CHECK(g_prog[2] == 3 && g_pmt[2] == 0x0102);

    /* 3. bad CRC: the section must be rejected, not reported */
    g_sections = 0;
    build_pat(3, 0, 1);
    CHECK(crc32_mpeg2(g_sec, g_sec_len) != 0);
    to_ts(ts, g_sec, g_sec_len, 3);
    CHECK(demux_push(ts, TS_PACKET_SIZE) == 0);
    CHECK(g_sections == 0);

    /* 4. continuity break mid-section: tail must not be delivered */
    g_sections = 0;
    build_pat(48, 0, 0);
    n = to_ts(ts, g_sec, g_sec_len, 5);
    uint8_t cc_second = (uint8_t)(ts[TS_PACKET_SIZE + 3] & 0x0Fu);
    ts[TS_PACKET_SIZE + 3] = (uint8_t)(0x10u | ((cc_second + 4) & 0x0Fu));   /* gap */
    CHECK(demux_push(ts, n) == 0);
    CHECK(g_sections == 0);

    /* 5. slot bookkeeping */
    CHECK(demux_open(0x1FFF, 0, on_section, 0) < 0);      /* null PID refused */
    CHECK(demux_open(0x0100, 0, on_section, 0) == 1);
    CHECK(demux_close(0x0100) == 0);
    CHECK(demux_slot(1) == 0);
    CHECK(demux_packets_seen() >= 5);
    CHECK(demux_packets_dropped() >= 1);

    hal_printf("%s: %d failure(s), %u packets seen, %u dropped\n",
               g_fail ? "FAILED" : "PASS", g_fail,
               (unsigned)demux_packets_seen(), (unsigned)demux_packets_dropped());
    return g_fail ? 1 : 0;
}
