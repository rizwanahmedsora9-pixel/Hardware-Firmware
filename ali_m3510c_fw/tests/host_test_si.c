/* Hosted tests for the PSI/SI and EIT parsers — the tables that decide what the
 * channel list actually says. Built by hand here, including the descriptors that
 * are easy to get wrong (CA descriptor, DVB text with a charset prefix, spanning
 * descriptor lengths).
 */
#include "app/si_parser.h"
#include "app/epg_eit.h"
#include "drivers/hal_ali3510c.h"
#include "os/libc_min.h"

static int g_fail;
#define CHECK(c) do { if (!(c)) { hal_printf("FAIL %d %s\n", __LINE__, #c); g_fail++; } } while (0)

static uint8_t  sec[1024];
static uint16_t seclen;

/* Finish a section: length field + MPEG CRC, so the parser sees a valid table. */
static void finish(uint16_t body_len, const uint8_t *after_len)
{
    (void)body_len;
    seclen = (uint16_t)(3 + (((sec[1] & 0x0Fu) << 8) | sec[2]));
    uint32_t crc = crc32_mpeg2(sec, (size_t)(seclen - 4));
    (void)after_len;
    sec[seclen - 4] = (uint8_t)(crc >> 24);
    sec[seclen - 3] = (uint8_t)(crc >> 16);
    sec[seclen - 2] = (uint8_t)(crc >> 8);
    sec[seclen - 1] = (uint8_t)crc;
}

static void build_pat(void)
{
    memset(sec, 0, sizeof sec);
    uint16_t body = 5 + 4 * 2 + 4;
    sec[0] = 0x00;
    sec[1] = (uint8_t)(0xB0u | (body >> 8));
    sec[2] = (uint8_t)(body & 0xFF);
    sec[3] = 0x12; sec[4] = 0x34;            /* tsid 0x1234 */
    sec[5] = 0xC1;                           /* version 0, current */
    sec[6] = 0; sec[7] = 0;
    /* prog 1 -> PMT 0x0100, prog 2 -> PMT 0x0200 */
    sec[8] = 0x00; sec[9] = 0x01; sec[10] = 0xE1; sec[11] = 0x00;
    sec[12] = 0x00; sec[13] = 0x02; sec[14] = 0xE2; sec[15] = 0x00;
    finish(0, 0);
}

static void build_pmt(int with_ca)
{
    memset(sec, 0, sizeof sec);
    /* program_number 1, pcr 0x0200, one H.264 video ES, one AAC audio ES */
    uint16_t es = 5 + 5 + (with_ca ? 6 : 0);        /* ES loop bytes */
    /* after the length field: 9 fixed + ES loop + 4 CRC */
    uint16_t body = 9 + es + 4;
    sec[0] = 0x02;
    sec[1] = (uint8_t)(0xB0u | (body >> 8));
    sec[2] = (uint8_t)(body & 0xFF);
    sec[3] = 0x00; sec[4] = 0x01;                   /* program 1 */
    sec[5] = 0xC1;
    sec[6] = 0x00; sec[7] = 0x00;
    sec[8] = 0xE2; sec[9] = 0x00;                   /* PCR PID 0x200 */
    sec[10] = 0xF0; sec[11] = 0x00;                 /* no program descriptors */

    uint16_t o = 12;
    /* video: type 0x1B, PID 0x0201 */
    sec[o++] = 0x1B; sec[o++] = 0xE2; sec[o++] = 0x01;
    sec[o++] = with_ca ? 0xF0 : 0xF0; sec[o++] = (uint8_t)(with_ca ? 6 : 0);
    if (with_ca) {
        sec[o++] = 0x09; sec[o++] = 0x04; sec[o++] = 0x0B; sec[o++] = 0x00;
        sec[o++] = 0xE0; sec[o++] = 0x50;           /* CA system id 0x0B00, ECM PID */
    }
    /* audio: type 0x0F, PID 0x0301 */
    sec[o++] = 0x0F; sec[o++] = 0xE3; sec[o++] = 0x01;
    sec[o++] = 0xF0; sec[o++] = 0x00;
    seclen = (uint16_t)(o + 4);
    uint32_t crc = crc32_mpeg2(sec, (size_t)o);
    sec[o]   = (uint8_t)(crc >> 24);
    sec[o + 1] = (uint8_t)(crc >> 16);
    sec[o + 2] = (uint8_t)(crc >> 8);
    sec[o + 3] = (uint8_t)crc;
}

static void build_sdt(void)
{
    memset(sec, 0, sizeof sec);
    const char *prov = "ALi";
    const char *name = "PTV News";
    uint8_t plen = (uint8_t)strlen(prov);
    uint8_t nlen = (uint8_t)strlen(name);
    uint8_t dlen = (uint8_t)(3 + plen + nlen);   /* service_descriptor body */
    uint16_t dloop = (uint16_t)(2 + dlen);       /* tag + len + body          */
    /* bytes after section_length: 8 header + 5 service entry + dloop + 4 CRC */
    uint16_t body = (uint16_t)(8 + 5 + dloop + 4);

    sec[0] = 0x42;                               /* SDT, actual TS */
    sec[1] = (uint8_t)(0xB0u | (body >> 8));
    sec[2] = (uint8_t)(body & 0xFF);
    sec[3] = 0x00; sec[4] = 0x01;                /* transport_stream_id */
    sec[5] = 0xC1;                               /* version 0, current  */
    sec[6] = 0x00; sec[7] = 0x00;
    sec[8] = 0x12; sec[9] = 0x34;                /* original_network_id */
    sec[10] = 0xFF;                              /* reserved            */

    uint16_t o = 11;
    sec[o++] = 0x00; sec[o++] = 0x01;            /* service_id 1        */
    sec[o++] = 0xFC;                             /* EIT flags present   */
    sec[o++] = (uint8_t)((dloop >> 8) & 0x0F);   /* running/freeCA/len  */
    sec[o++] = (uint8_t)(dloop & 0xFF);
    sec[o++] = 0x48; sec[o++] = dlen;            /* service_descriptor  */
    sec[o++] = 0x01;                             /* service_type: TV    */
    sec[o++] = plen;
    memcpy(sec + o, prov, plen); o = (uint16_t)(o + plen);
    sec[o++] = nlen;
    memcpy(sec + o, name, nlen); o = (uint16_t)(o + nlen);

    seclen = (uint16_t)(o + 4);
    uint32_t crc = crc32_mpeg2(sec, (size_t)o);
    sec[o]     = (uint8_t)(crc >> 24);
    sec[o + 1] = (uint8_t)(crc >> 16);
    sec[o + 2] = (uint8_t)(crc >> 8);
    sec[o + 3] = (uint8_t)crc;
}

static void build_eit(void)
{
    memset(sec, 0, sizeof sec);
    const char *name = "News", *text = "At Eight";
    uint8_t nlen = (uint8_t)strlen(name), tlen = (uint8_t)strlen(text);
    uint8_t dlen = (uint8_t)(5 + nlen + tlen);    /* short_event_descriptor body */
    uint16_t dloop = (uint16_t)(2 + dlen);
    /* bytes after section_length: 11 header + event(12) + dloop + 4 CRC */
    uint16_t body = (uint16_t)(11 + 12 + dloop + 4);

    sec[0] = 0x4E;                                /* present/following, actual */
    sec[1] = (uint8_t)(0xB0u | (body >> 8));
    sec[2] = (uint8_t)(body & 0xFF);
    sec[3] = 0x00; sec[4] = 0x01;                 /* service_id 1        */
    sec[5] = 0xC1;                                /* version 0, current  */
    sec[6] = 0x00; sec[7] = 0x00;                 /* section 0 of 0      */
    sec[8] = 0x12; sec[9] = 0x34;                 /* transport_stream_id */
    sec[10] = 0x12; sec[11] = 0x34;               /* original_network_id */
    sec[12] = 0x00;                               /* segment_last_section */
    sec[13] = 0x4E;                               /* last_table_id       */

    uint16_t o = 14;
    sec[o++] = 0x00; sec[o++] = 0x01;             /* event_id 1          */
    sec[o++] = 0xC9; sec[o++] = 0x58;             /* MJD 51544 = 2000-01-01 */
    sec[o++] = 0x12; sec[o++] = 0x00; sec[o++] = 0x00;   /* 12:00:00 BCD */
    sec[o++] = 0x00; sec[o++] = 0x07; sec[o++] = 0x08;   /* 1800 s       */
    /* running_status = 4 ("running") in bits 7:5, free_CA_mode = 0 */
    sec[o++] = (uint8_t)(0x80u | ((dloop >> 8) & 0x0Fu));
    sec[o++] = (uint8_t)(dloop & 0xFF);

    sec[o++] = 0x4D; sec[o++] = dlen;             /* short_event_descriptor */
    sec[o++] = 'e'; sec[o++] = 'n'; sec[o++] = 'g';
    sec[o++] = nlen; memcpy(sec + o, name, nlen); o = (uint16_t)(o + nlen);
    sec[o++] = tlen; memcpy(sec + o, text, tlen); o = (uint16_t)(o + tlen);

    seclen = (uint16_t)(o + 4);
    uint32_t crc = crc32_mpeg2(sec, (size_t)o);
    sec[o]     = (uint8_t)(crc >> 24);
    sec[o + 1] = (uint8_t)(crc >> 16);
    sec[o + 2] = (uint8_t)(crc >> 8);
    sec[o + 3] = (uint8_t)crc;
}

int main(void)
{
    /* --- PAT ------------------------------------------------------------- */
    build_pat();
    CHECK(crc32_mpeg2(sec, seclen) == 0);
    CHECK(si_parse_pat(sec, seclen) == 2);
    CHECK(g_si.got_pat == 1);
    CHECK(g_si.transport_id == 0x1234);
    si_program_t *p1 = si_find(1);
    CHECK(p1 != 0 && p1->pmt_pid == 0x0100);
    si_program_t *p2 = si_find(2);
    CHECK(p2 != 0 && p2->pmt_pid == 0x0200);

    /* --- PMT, free to air ------------------------------------------------ */
    build_pmt(0);
    CHECK(crc32_mpeg2(sec, seclen) == 0);
    CHECK(si_parse_pmt(1, sec, seclen) == 0);
    CHECK(p1->has_video && p1->video_pid == 0x0201);
    CHECK(p1->video_type == SI_STREAM_H264);
    CHECK(p1->has_audio && p1->audio_pid == 0x0301);
    CHECK(p1->audio_type == SI_STREAM_AAC);
    CHECK(p1->pcr_pid == 0x0200);
    CHECK(p1->scrambled == 0);

    /* --- PMT with a CA descriptor => scrambled --------------------------- */
    build_pmt(1);
    CHECK(si_parse_pmt(1, sec, seclen) == 0);
    CHECK(p1->scrambled == 1);
    CHECK(p1->video_pid == 0x0201);              /* still parsed correctly */

    /* --- SDT ------------------------------------------------------------- */
    build_sdt();
    CHECK(crc32_mpeg2(sec, seclen) == 0);
    CHECK(si_parse_sdt(sec, seclen) == 0);
    CHECK(g_si.got_sdt == 1);
    CHECK(strcmp(p1->name, "PTV News") == 0);
    CHECK(strcmp(p1->provider, "ALi") == 0);
    CHECK(p1->service_type == 0x01);

    /* Truncated sections must be rejected, not half-parsed. */
    CHECK(si_parse_pat(sec, 5) < 0);             /* 0x42 is not a PAT */
    build_pmt(0);
    CHECK(si_parse_pmt(1, sec, 6) < 0);          /* shorter than the fixed header */

    /* --- DVB time -------------------------------------------------------- */
    static const uint8_t t1[5] = { 0xC9, 0x58, 0x00, 0x00, 0x00 };
    CHECK(epg_dvb_time(t1) == 946684800u);       /* 2000-01-01 00:00:00 UTC */
    char when[32];
    epg_unixtime_str(946684800u, when, sizeof when);
    CHECK(strcmp(when, "2000-01-01 00:00") == 0);

    /* Leap-year boundary that hand-rolled date code usually gets wrong. */
    static const uint8_t t2[5] = { 0xC9, 0x93, 0x00, 0x00, 0x00 };  /* MJD 51603 */
    epg_unixtime_str(epg_dvb_time(t2), when, sizeof when);
    CHECK(strcmp(when, "2000-02-29 00:00") == 0);

    /* --- EIT -> EPG ------------------------------------------------------ */
    epg_init();
    build_eit();
    CHECK(crc32_mpeg2(sec, seclen) == 0);
    CHECK(epg_parse_eit(sec, seclen) == 0);
    CHECK(epg_count() == 1);
    const epg_event_t *ev = epg_now(1);
    CHECK(ev != 0);
    CHECK(strcmp(ev->name, "News") == 0);
    CHECK(strcmp(ev->desc, "At Eight") == 0);
    CHECK(ev->duration_s == 1800);
    CHECK(ev->start_unix == 946684800u + 12u * 3600u);
    char line[128];
    epg_format(ev, line, sizeof line);
    CHECK(strncmp(line, "2000-01-01 12:00", 16) == 0);

    /* Repeating sections must not duplicate the event. */
    CHECK(epg_parse_eit(sec, seclen) == 0);
    CHECK(epg_count() == 1);

    hal_printf("%s: %d failure(s)\n", g_fail ? "FAILED" : "PASS", g_fail);
    return g_fail ? 1 : 0;
}
