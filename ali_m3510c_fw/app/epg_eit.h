/* EPG from EIT: present/following (0x4E) and the 8-day schedule (0x50..0x5F).
 *
 * Satellite EITs are fragmented across many sections and repeat every few
 * seconds, so this keeps a bounded event table per service and overwrites older
 * entries instead of growing without limit — a receiver that allocates for EPG
 * runs out of memory on a busy transponder.
 */
#ifndef EPG_EIT_H
#define EPG_EIT_H

#include <stdint.h>
#include <stddef.h>

#define EPG_MAX_EVENTS      256
#define EPG_NAME_LEN        48
#define EPG_DESC_LEN        96
#define EPG_PID             0x0012

typedef struct {
    uint16_t service_id;
    uint16_t event_id;
    uint32_t start_unix;
    uint32_t duration_s;
    uint8_t  running;               /* 1 = on air now */
    uint8_t  has_desc;
    char     name[EPG_NAME_LEN];
    char     desc[EPG_DESC_LEN];
} epg_event_t;

int  epg_init(void);
int  epg_begin(void);               /* subscribe to PID 0x12 */
int  epg_end(void);
int  epg_parse_eit(const uint8_t *sec, uint16_t len);
const epg_event_t *epg_now(uint16_t service_id);
const epg_event_t *epg_next(uint16_t service_id);
const epg_event_t *epg_at(int idx);
int  epg_count(void);
void epg_dump(void);

/* DVB time: 16-bit MJD + 24-bit BCD hh:mm:ss -> Unix seconds (UTC). */
uint32_t epg_dvb_time(const uint8_t *p);
void     epg_unixtime_str(uint32_t unix_s, char *out, size_t cap);
int      epg_format(const epg_event_t *ev, char *out, size_t cap);

#endif /* EPG_EIT_H */
