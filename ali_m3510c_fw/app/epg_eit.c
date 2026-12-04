#include "app/epg_eit.h"
#include "drivers/hal_demux.h"
#include "drivers/hal_ali3510c.h"
#include "os/libc_min.h"

static epg_event_t s_ev[EPG_MAX_EVENTS];
static int s_count;

#define JAN_1_1970_MJD  40587u

int epg_init(void)
{
    memset(s_ev, 0, sizeof s_ev);
    s_count = 0;
    return 0;
}

int epg_count(void) { return s_count; }

const epg_event_t *epg_at(int idx)
{
    return (idx >= 0 && idx < s_count) ? &s_ev[idx] : 0;
}

uint32_t epg_dvb_time(const uint8_t *p)
{
    if (!p) return 0;
    uint16_t mjd = (uint16_t)((p[0] << 8) | p[1]);
    if (mjd < JAN_1_1970_MJD) return 0;
    uint32_t days = (uint32_t)(mjd - JAN_1_1970_MJD);
    uint32_t hh = bcd_to_bin(p[2]);
    uint32_t mm = bcd_to_bin(p[3]);
    uint32_t ss = bcd_to_bin(p[4]);
    if (hh > 23 || mm > 59 || ss > 59) return 0;
    return days * 86400u + hh * 3600u + mm * 60u + ss;
}

void epg_unixtime_str(uint32_t t, char *out, size_t cap)
{
    if (!out || cap < 20) return;
    /* Days since epoch -> civil date (Howard Hinnant's algorithm, shifted). */
    uint32_t days = t / 86400u;
    uint32_t rem  = t % 86400u;
    uint32_t z = days + 719468u;
    uint32_t era = z / 146097u;
    uint32_t doe = z - era * 146097u;
    uint32_t yoe = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
    uint32_t y = yoe + era * 400u;
    uint32_t doy = doe - (365u * yoe + yoe / 4u - yoe / 100u);
    uint32_t mp = (5u * doy + 2u) / 153u;
    uint32_t d = doy - (153u * mp + 2u) / 5u + 1u;
    uint32_t m = (mp < 10u) ? mp + 3u : mp - 9u;
    if (m <= 2u) y++;
    snprintf(out, cap, "%04u-%02u-%02u %02u:%02u",
             (unsigned)y, (unsigned)m, (unsigned)d,
             (unsigned)(rem / 3600u), (unsigned)((rem % 3600u) / 60u));
}

static epg_event_t *find_or_slot(uint16_t service_id, uint16_t event_id)
{
    int free_idx = -1;
    int oldest = 0;
    for (int i = 0; i < s_count; i++) {
        if (s_ev[i].service_id == service_id && s_ev[i].event_id == event_id) return &s_ev[i];
        if (s_ev[i].start_unix < s_ev[oldest].start_unix) oldest = i;
    }
    if (s_count < EPG_MAX_EVENTS) free_idx = s_count++;
    else free_idx = oldest;                 /* evict the earliest event */
    memset(&s_ev[free_idx], 0, sizeof s_ev[free_idx]);
    s_ev[free_idx].service_id = service_id;
    s_ev[free_idx].event_id = event_id;
    return &s_ev[free_idx];
}

static void parse_descriptors(epg_event_t *ev, const uint8_t *p, uint16_t len)
{
    uint16_t off = 0;
    while (off + 2 <= len) {
        uint8_t tag = p[off];
        uint8_t dlen = p[off + 1];
        if ((uint16_t)(off + 2 + dlen) > len) break;
        const uint8_t *d = p + off + 2;

        if (tag == 0x4D && dlen >= 5) {                 /* short_event */
            uint8_t nlen = d[3];
            if ((uint16_t)(4 + nlen) <= dlen) {
                size_t n = nlen < EPG_NAME_LEN - 1 ? nlen : EPG_NAME_LEN - 1;
                memcpy(ev->name, d + 4, n);
                ev->name[n] = '\0';
                uint16_t toff = (uint16_t)(4 + nlen);
                if (toff < dlen) {
                    uint8_t tlen = d[toff];
                    if ((uint16_t)(toff + 1 + tlen) <= dlen) {
                        size_t t = tlen < EPG_DESC_LEN - 1 ? tlen : EPG_DESC_LEN - 1;
                        memcpy(ev->desc, d + toff + 1, t);
                        ev->desc[t] = '\0';
                        ev->has_desc = 1;
                    }
                }
            }
        } else if (tag == 0x4E && dlen >= 5) {          /* extended_event */
            uint8_t ilen = d[4];
            uint16_t toff = (uint16_t)(5 + ilen);
            if (toff < dlen && !ev->has_desc) {
                uint8_t tlen = d[toff];
                if ((uint16_t)(toff + 1 + tlen) <= dlen) {
                    size_t t = tlen < EPG_DESC_LEN - 1 ? tlen : EPG_DESC_LEN - 1;
                    memcpy(ev->desc, d + toff + 1, t);
                    ev->desc[t] = '\0';
                    ev->has_desc = 1;
                }
            }
        }
        off = (uint16_t)(off + 2 + dlen);
    }
}

int epg_parse_eit(const uint8_t *sec, uint16_t len)
{
    if (!sec || len < 14) return -1;
    if (sec[0] < 0x4E || sec[0] > 0x6F) return -2;
    uint16_t sec_len = (uint16_t)(3 + (((sec[1] & 0x0Fu) << 8) | sec[2]));
    if (sec_len > len || sec_len < 14) return -3;

    uint16_t service_id = (uint16_t)((sec[3] << 8) | sec[4]);
    uint8_t  segment_last = sec[13];

    uint16_t off = 14;
    while (off + 12 <= (uint16_t)(sec_len - 4)) {
        uint16_t event_id = (uint16_t)((sec[off] << 8) | sec[off + 1]);
        uint32_t start = epg_dvb_time(sec + off + 2);
        uint32_t dur = (((uint32_t)sec[off + 7] << 16) | ((uint32_t)sec[off + 8] << 8) |
                        sec[off + 9]) & 0x00FFFFFFu;
        /* Byte +10 carries running_status in bits 7:5, free_CA_mode in bit 4,
         * and the top 4 bits of the descriptors_loop_length in bits 3:0. */
        uint8_t  running = (uint8_t)((sec[off + 10] >> 5) & 0x07u);
        uint16_t dloop = (uint16_t)(((sec[off + 10] & 0x0Fu) << 8) | sec[off + 11]);
        uint16_t dstart = (uint16_t)(off + 12);
        if ((uint16_t)(dstart + dloop) > (uint16_t)(sec_len - 4)) break;

        epg_event_t *ev = find_or_slot(service_id, event_id);
        if (ev) {
            ev->start_unix = start;
            ev->duration_s = dur;
            ev->running = (running == 4) ? 1 : 0;   /* 4 = running */
            parse_descriptors(ev, sec + dstart, dloop);
        }
        off = (uint16_t)(dstart + dloop);
    }
    (void)segment_last;
    return 0;
}

const epg_event_t *epg_now(uint16_t service_id)
{
    for (int i = 0; i < s_count; i++)
        if (s_ev[i].service_id == service_id && s_ev[i].running) return &s_ev[i];
    return 0;
}

const epg_event_t *epg_next(uint16_t service_id)
{
    const epg_event_t *now = epg_now(service_id);
    const epg_event_t *best = 0;
    for (int i = 0; i < s_count; i++) {
        if (s_ev[i].service_id != service_id) continue;
        if (s_ev[i].running) continue;
        if (now && s_ev[i].start_unix <= now->start_unix) continue;
        if (!best || s_ev[i].start_unix < best->start_unix) best = &s_ev[i];
    }
    return best;
}

int epg_format(const epg_event_t *ev, char *out, size_t cap)
{
    if (!ev || !out) return -1;
    char when[24];
    epg_unixtime_str(ev->start_unix, when, sizeof when);
    snprintf(out, cap, "%s (%u min) %s", when,
             (unsigned)(ev->duration_s / 60u), ev->name[0] ? ev->name : "no title");
    return 0;
}

static void on_eit(uint16_t pid, uint8_t tid, const uint8_t *sec, uint16_t len, void *ctx)
{
    (void)pid; (void)tid; (void)ctx;
    epg_parse_eit(sec, len);
}

int epg_begin(void) { return demux_open(EPG_PID, 0, on_eit, 0) < 0 ? -1 : 0; }
int epg_end(void)   { return demux_close(EPG_PID); }

void epg_dump(void)
{
    hal_printf("[epg] %d events\n", s_count);
    char line[128];
    for (int i = 0; i < s_count; i++) {
        epg_format(&s_ev[i], line, sizeof line);
        hal_printf("  svc %04X ev %04X %s%s\n", s_ev[i].service_id, s_ev[i].event_id,
                   line, s_ev[i].running ? "  [ON AIR]" : "");
    }
}
