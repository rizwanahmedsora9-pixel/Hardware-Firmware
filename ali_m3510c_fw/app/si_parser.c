#include "app/si_parser.h"
#include "drivers/hal_demux.h"
#include "drivers/hal_ali3510c.h"
#include "os/libc_min.h"

si_ctx_t g_si;

static uint16_t s_pmt_pids[SI_MAX_PROGRAMS];
static int s_pmt_open[SI_MAX_PROGRAMS];

static uint16_t rd16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }

/* DVB text: a leading 0x01..0x1F selects a character table. Only Latin-1 (0x01
 * and 0x02..0x0F fall back to it) and the default table are converted; anything
 * else is copied byte-for-byte rather than dropped, which keeps the name
 * recognisable even when it is not perfectly transcoded. */
static void copy_dvb_text(char *dst, size_t cap, const uint8_t *src, uint16_t len)
{
    size_t o = 0;
    uint16_t i = 0;
    if (len && src[0] < 0x20) i = 1;
    for (; i < len && o + 1 < cap; i++) {
        uint8_t c = src[i];
        if (c == 0x8A) c = '\n';
        else if (c < 0x20) c = ' ';
        dst[o++] = (char)c;
    }
    dst[o] = '\0';
    while (o && dst[o - 1] == ' ') dst[--o] = '\0';
}

static si_program_t *slot_for(uint16_t program_number)
{
    for (int i = 0; i < g_si.count; i++)
        if (g_si.prog[i].program_number == program_number) return &g_si.prog[i];
    if (g_si.count >= SI_MAX_PROGRAMS) return 0;
    memset(&g_si.prog[g_si.count], 0, sizeof g_si.prog[0]);
    g_si.prog[g_si.count].program_number = program_number;
    return &g_si.prog[g_si.count++];
}

int si_parse_pat(const uint8_t *sec, uint16_t len)
{
    if (!sec || len < 12) return -1;
    if (sec[0] != 0x00) return -2;
    uint16_t sec_len = (uint16_t)(3 + (((sec[1] & 0x0Fu) << 8) | sec[2]));
    if (sec_len > len || sec_len < 12) return -3;

    g_si.transport_id = rd16(sec + 3);
    g_si.pat_version  = (uint8_t)((sec[5] >> 1) & 0x1Fu);
    g_si.got_pat = 1;
    g_si.sections_seen++;

    for (uint16_t off = 8; off + 4 <= (uint16_t)(sec_len - 4); off += 4) {
        uint16_t prog = rd16(sec + off);
        uint16_t pid  = (uint16_t)(rd16(sec + off + 2) & 0x1FFFu);
        if (prog == 0) continue;                     /* network PID, not a service */
        si_program_t *s = slot_for(prog);
        if (!s) { g_si.sections_bad++; continue; }
        s->pmt_pid = pid;
    }
    return g_si.count;
}

int si_parse_pmt(uint16_t program_number, const uint8_t *sec, uint16_t len)
{
    if (!sec || len < 16) return -1;
    if (sec[0] != 0x02) return -2;
    uint16_t sec_len = (uint16_t)(3 + (((sec[1] & 0x0Fu) << 8) | sec[2]));
    if (sec_len > len || sec_len < 16) return -3;

    si_program_t *s = slot_for(program_number);
    if (!s) return -4;

    s->pcr_pid = (uint16_t)(rd16(sec + 8) & 0x1FFFu);
    uint16_t pil = (uint16_t)(((sec[10] & 0x0Fu) << 8) | sec[11]);
    uint16_t off = (uint16_t)(12 + pil);
    if (off > sec_len - 4) return -5;

    while (off + 5 <= (uint16_t)(sec_len - 4)) {
        uint8_t  stype = sec[off];
        uint16_t epid  = (uint16_t)(rd16(sec + off + 1) & 0x1FFFu);
        uint16_t esil  = (uint16_t)(((sec[off + 3] & 0x0Fu) << 8) | sec[off + 4]);
        uint16_t end   = (uint16_t)(off + 5 + esil);
        if (end > (uint16_t)(sec_len - 4)) break;

        uint8_t tag = 0;
        for (uint16_t d = (uint16_t)(off + 5); d + 2 <= end; d = (uint16_t)(d + 2 + sec[d + 1])) {
            tag = sec[d];
            if (tag == 0x09) s->scrambled = 1;       /* CA descriptor */
        }

        switch (stype) {
        case SI_STREAM_MPEG2_VIDEO:
        case SI_STREAM_H264:
        case SI_STREAM_HEVC:
            if (!s->has_video) { s->video_pid = epid; s->video_type = stype; s->has_video = 1; }
            break;
        case SI_STREAM_MPEG1_AUDIO:
        case SI_STREAM_MPEG2_AUDIO:
        case SI_STREAM_AAC:
        case SI_STREAM_AC3:
        case SI_STREAM_EAC3:
            if (!s->has_audio) { s->audio_pid = epid; s->audio_type = stype; s->has_audio = 1; }
            break;
        default:
            break;
        }
        off = end;
    }
    return 0;
}

int si_parse_sdt(const uint8_t *sec, uint16_t len)
{
    if (!sec || len < 15) return -1;
    if (sec[0] != 0x42 && sec[0] != 0x46) return -2;
    uint16_t sec_len = (uint16_t)(3 + (((sec[1] & 0x0Fu) << 8) | sec[2]));
    if (sec_len > len || sec_len < 15) return -3;

    g_si.network_id = rd16(sec + 8);
    g_si.sdt_version = (uint8_t)((sec[5] >> 1) & 0x1Fu);
    g_si.got_sdt = 1;
    g_si.sections_seen++;

    uint16_t off = 11;
    while (off + 5 <= (uint16_t)(sec_len - 4)) {
        uint16_t service_id = rd16(sec + off);
        uint16_t dloop = (uint16_t)(((sec[off + 3] & 0x0Fu) << 8) | sec[off + 4]);
        uint16_t dend = (uint16_t)(off + 5 + dloop);
        if (dend > (uint16_t)(sec_len - 4)) break;

        uint16_t d = (uint16_t)(off + 5);
        while (d + 2 <= dend) {
            uint8_t tag = sec[d];
            uint8_t dlen = sec[d + 1];
            if ((uint16_t)(d + 2 + dlen) > dend) break;
            if (tag == 0x48 && dlen >= 3) {            /* service_descriptor */
                uint8_t stype = sec[d + 2];
                uint8_t plen = sec[d + 3];
                si_program_t *s = slot_for(service_id);
                if (s && (uint16_t)(4 + plen) < dlen) {
                    s->service_type = stype;
                    copy_dvb_text(s->provider, SI_PROVIDER_NAME, sec + d + 4, plen);
                    uint16_t nlen = (uint16_t)(sec[d + 4 + plen]);
                    uint16_t noff = (uint16_t)(d + 5 + plen);
                    if (noff + nlen <= (uint16_t)(d + 2 + dlen))
                        copy_dvb_text(s->name, SI_SERVICE_NAME, sec + noff, nlen);
                }
            }
            d = (uint16_t)(d + 2 + dlen);
        }
        off = dend;
    }
    return 0;
}

/* --- section plumbing ---------------------------------------------------- */

static void on_psi(uint16_t pid, uint8_t table_id, const uint8_t *sec, uint16_t len, void *ctx)
{
    (void)pid; (void)ctx;
    switch (table_id) {
    case 0x00: si_parse_pat(sec, len); break;
    case 0x02: {
        /* Which program does this PMT belong to? Match on the PID we opened. */
        for (int i = 0; i < g_si.count; i++) {
            if (s_pmt_open[i] && g_si.prog[i].pmt_pid == pid) {
                si_parse_pmt(g_si.prog[i].program_number, sec, len);
                break;
            }
        }
        break;
    }
    case 0x42: case 0x46: si_parse_sdt(sec, len); break;
    default: break;
    }
}

int si_begin(void)
{
    memset(&g_si, 0, sizeof g_si);
    memset(s_pmt_open, 0, sizeof s_pmt_open);
    return demux_open(0x0000, 0, on_psi, 0) < 0 ? -1 : 0;
}

int si_end(void)
{
    for (int i = 0; i < g_si.count; i++) {
        if (s_pmt_open[i]) { demux_close(g_si.prog[i].pmt_pid); s_pmt_open[i] = 0; }
    }
    demux_close(0x0010);            /* NIT/SDT/BAT */
    demux_close(0x0011);            /* SDT/BAT */
    demux_close(0x0000);
    return 0;
}

int si_collect(uint32_t timeout_ms)
{
    uint32_t t0 = hal_millis();
    int sdt_open = 0;

    while ((hal_millis() - t0) < timeout_ms) {
        demux_poll();

        /* Open the PMT of every program we learned from the PAT, and the SDT
         * (PID 0x11 carries the actual transport stream's table). */
        if (g_si.got_pat) {
            for (int i = 0; i < g_si.count; i++) {
                if (!s_pmt_open[i] && g_si.prog[i].pmt_pid) {
                    if (demux_open(g_si.prog[i].pmt_pid, 0, on_psi, 0) >= 0) s_pmt_open[i] = 1;
                }
            }
            if (!sdt_open) {
                if (demux_open(0x0011, 0, on_psi, 0) >= 0) sdt_open = 1;
            }
        }

        if (g_si.got_pat) {
            int named = 0, with_pids = 0;
            for (int i = 0; i < g_si.count; i++) {
                if (g_si.prog[i].name[0]) named++;
                if (g_si.prog[i].has_video || g_si.prog[i].has_audio) with_pids++;
            }
            if (g_si.got_sdt && named == g_si.count && with_pids == g_si.count) return 0;
        }
        hal_delay_ms(5);
    }
    return (g_si.got_pat) ? 1 : -1;       /* 1 = partial but usable */
}

si_program_t *si_find(uint16_t program_number)
{
    for (int i = 0; i < g_si.count; i++)
        if (g_si.prog[i].program_number == program_number) return &g_si.prog[i];
    return 0;
}

void si_dump(void)
{
    hal_printf("[si] tsid 0x%04X onid 0x%04X, %d programs (pat %u, sdt %u)\n",
               g_si.transport_id, g_si.network_id, g_si.count,
               g_si.got_pat, g_si.got_sdt);
    for (int i = 0; i < g_si.count; i++) {
        const si_program_t *p = &g_si.prog[i];
        hal_printf("  %4u  v=%04X/%02X a=%04X/%02X %s%s  \"%s\"\n",
                   p->program_number, p->video_pid, p->video_type,
                   p->audio_pid, p->audio_type,
                   p->scrambled ? "SCR " : "FTA ", p->has_video ? "" : "(no video)",
                   p->name[0] ? p->name : "?");
    }
}
