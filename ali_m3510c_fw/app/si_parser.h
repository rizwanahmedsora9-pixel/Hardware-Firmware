/* PSI/SI parsing: PAT -> per-program PMT -> SDT names.
 *
 * Scoped to what a satellite receiver actually needs to build a channel list:
 * program numbers, elementary PIDs and stream types, the CA flag, and the SDT
 * service name. Everything is parsed from the section body with explicit bounds
 * checks; no field is trusted because the CRC already passed.
 */
#ifndef SI_PARSER_H
#define SI_PARSER_H

#include <stdint.h>

#define SI_MAX_PROGRAMS     64
#define SI_SERVICE_NAME     64
#define SI_PROVIDER_NAME    32

#define SI_STREAM_MPEG2_VIDEO   0x02u
#define SI_STREAM_H264          0x1Bu
#define SI_STREAM_HEVC          0x24u
#define SI_STREAM_MPEG1_AUDIO   0x03u
#define SI_STREAM_MPEG2_AUDIO   0x04u
#define SI_STREAM_AAC           0x0Fu
#define SI_STREAM_AC3           0x81u
#define SI_STREAM_EAC3          0x87u
#define SI_STREAM_PRIVATE       0x06u

typedef struct {
    uint16_t program_number;
    uint16_t pmt_pid;
    uint16_t pcr_pid;
    uint16_t video_pid;
    uint16_t audio_pid;
    uint8_t  video_type;
    uint8_t  audio_type;
    uint8_t  scrambled;
    uint8_t  has_video;
    uint8_t  has_audio;
    uint8_t  service_type;          /* SDT: 0x01 TV, 0x02 radio */
    char     name[SI_SERVICE_NAME];
    char     provider[SI_PROVIDER_NAME];
} si_program_t;

typedef struct {
    uint16_t     transport_id;
    uint16_t     network_id;
    uint8_t      pat_version;
    uint8_t      sdt_version;
    uint8_t      got_pat;
    uint8_t      got_sdt;
    int          count;
    si_program_t prog[SI_MAX_PROGRAMS];
    uint32_t     sections_seen;
    uint32_t     sections_bad;
} si_ctx_t;

extern si_ctx_t g_si;

int  si_begin(void);                       /* open PID 0 and collect a PAT */
int  si_end(void);
int  si_collect(uint32_t timeout_ms);      /* pump until PAT + SDT or timeout  */
si_program_t *si_find(uint16_t program_number);
void si_dump(void);                        /* console listing, bring-up aid */

/* Pure parsers — exposed so they can be unit-tested without a transport stream. */
int  si_parse_pat(const uint8_t *sec, uint16_t len);
int  si_parse_pmt(uint16_t program_number, const uint8_t *sec, uint16_t len);
int  si_parse_sdt(const uint8_t *sec, uint16_t len);

#endif /* SI_PARSER_H */
