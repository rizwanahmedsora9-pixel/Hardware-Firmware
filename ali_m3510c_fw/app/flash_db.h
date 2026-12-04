/* Shared data contract for the whole tree: the user database that lives in the
 * ping-pong banks at 0x3E0000 / 0x3F0000, and the OSD palette.
 *
 * Layout rules, all deliberate:
 *   - packed, so the on-flash image is byte-identical across compilers and
 *     across the 32-bit host (verification) and MIPS target (product);
 *   - fixed-width types only, no enums, no bitfields — bitfields change layout
 *     between compilers without warning;
 *   - every record has an explicit flag byte so fields can be added later
 *     without renumbering the array;
 *   - a trailing CRC32 covers everything above it (IEEE 802.3, init 0xFFFFFFFF,
 *     final xor). A bank whose CRC fails is ignored, never "repaired".
 *
 * sizeof(user_database_t) is ~42 KiB, comfortably inside one 64 KiB bank. */
#ifndef FLASH_DB_H
#define FLASH_DB_H

#include <stdint.h>
#include <stddef.h>

#define USERDB_MAGIC        0x55AA5A5Au
#define USERDB_VERSION      2u

#define MAX_SATS            32
#define MAX_TPS             256
#define MAX_CHANNELS        1000

#define SAT_NAME_LEN        20
#define CH_NAME_LEN         24
#define PIN_LEN             4
#define WIFI_SSID_LEN       33     /* 32 + NUL */
#define WIFI_PASS_LEN       65     /* 64 + NUL */

/* --- channel flags ------------------------------------------------------- */
#define CH_FLAG_SCRAMBLED   0x01u
#define CH_FLAG_LOCKED      0x02u     /* parental lock */
#define CH_FLAG_FAVORITE    0x04u
#define CH_FLAG_RADIO       0x08u     /* audio-only service */

/* --- database flags ------------------------------------------------------ */
#define DB_FLAG_FACTORY     0x01u
#define DB_FLAG_WIFI_ON     0x02u

/* --- OSD palette: ARGB1555, bit15 = opaque ------------------------------- */
#define OSD_ALPHA           0x8000u
#define COLOR_TRANSPARENT   0x0000u
#define COLOR_BLACK         (OSD_ALPHA | 0x0000u)
#define COLOR_WHITE         (OSD_ALPHA | 0x7FFFu)
#define COLOR_RED           (OSD_ALPHA | 0x7C00u)
#define COLOR_GREEN         (OSD_ALPHA | 0x03E0u)
#define COLOR_BLUE          (OSD_ALPHA | 0x001Fu)
#define COLOR_CYAN          (OSD_ALPHA | 0x03FFu)
#define COLOR_MAGENTA       (OSD_ALPHA | 0x7C1Fu)
#define COLOR_YELLOW        (OSD_ALPHA | 0x7FE0u)
#define COLOR_GREY          (OSD_ALPHA | 0x39E7u)
#define COLOR_DARKGREY      (OSD_ALPHA | 0x2104u)
#define COLOR_DARKBLUE      (OSD_ALPHA | 0x0010u)
#define COLOR_ORANGE        (OSD_ALPHA | 0x7C60u)

typedef struct __attribute__((packed)) {
    char     name[SAT_NAME_LEN];     /* NUL padded, never NUL-terminated-guaranteed */
    int16_t  orbital_x10;           /* 380 = 38.0 E, -550 = 55.0 W  */
    uint16_t lo_low_mhz;            /* C band 5150, Ku 9750        */
    uint16_t lo_high_mhz;           /* Ku 10600, C 5150            */
    uint8_t  diseqc_port;           /* 0..15                       */
    uint8_t  motor_pos;             /* stored position, 0 = none   */
    uint8_t  flags;                 /* SAT_FLAG_*                  */
    uint8_t  reserved;
} sat_record_t;

#define SAT_FLAG_22K        0x01u    /* high band via 22 kHz tone   */
#define SAT_FLAG_MOTOR      0x02u
#define SAT_FLAG_UNUSED     0x80u

typedef struct __attribute__((packed)) {
    uint16_t freq_mhz;              /* 5150 / 12595 ...            */
    uint16_t sym_ksps;              /* 27500, 30000 ...            */
    uint8_t  sat_idx;
    uint8_t  pol;                   /* 0 = H, 1 = V                */
    uint8_t  dvbs2;
    uint8_t  flags;                 /* TP_FLAG_*                   */
} tp_record_t;

#define TP_FLAG_LOCKED      0x01u    /* last scan locked it         */
#define TP_FLAG_FAVORITE    0x02u

typedef struct __attribute__((packed)) {
    char     name[CH_NAME_LEN];
    uint16_t tp_idx;
    uint16_t service_id;
    uint16_t video_pid;
    uint16_t audio_pid;
    uint16_t pcr_pid;
    uint8_t  video_type;            /* 0x01 MPEG-2, 0x1B H.264, 0x24 HEVC */
    uint8_t  audio_type;            /* 0x03 MP2, 0x0F AAC, 0x81 AC-3     */
    uint8_t  flags;                 /* CH_FLAG_*                          */
    uint8_t  fav_no;                /* 0 = not assigned                   */
    uint8_t  reserved[2];
} channel_record_t;

typedef struct __attribute__((packed)) {
    uint32_t magic;                 /* USERDB_MAGIC                        */
    uint32_t seq;                   /* monotonic; newest winning bank      */
    uint16_t version;               /* USERDB_VERSION                      */
    uint16_t num_sats;
    uint16_t num_tps;
    uint16_t num_channels;
    uint16_t last_channel;
    uint16_t active_sat;            /* UI cursor, not a channel index      */
    uint8_t  wifi_ssid[WIFI_SSID_LEN];
    uint8_t  wifi_pass[WIFI_PASS_LEN];
    uint8_t  pin[PIN_LEN];          /* digits, default 0000 = no lock      */
    uint8_t  flags;                 /* DB_FLAG_*                           */
    uint8_t  scan_fta_only;
    uint16_t reserved16;
    sat_record_t     sats[MAX_SATS];
    tp_record_t      tps[MAX_TPS];
    channel_record_t channels[MAX_CHANNELS];
    uint32_t crc32;                 /* over bytes [0, offsetof(crc32))     */
} user_database_t;

/* Fail the build, not the box, if the contract outgrows the bank. */
typedef char flash_db_size_assert[(sizeof(user_database_t) <= 0xF000) ? 1 : -1];
typedef char flash_db_crc_tail_assert[(offsetof(user_database_t, crc32) + 4u ==
                                       sizeof(user_database_t)) ? 1 : -1];

extern user_database_t g_db;

int      db_init(void);                       /* newest valid bank, else factory */
int      db_save(void);                       /* A/B ping-pong + verify          */
int      db_factory_defaults(void);
int      db_validate(const user_database_t *db);
uint32_t db_checksum(const user_database_t *db);

int  db_add_sat(const char *name, int16_t orbital_x10, uint16_t lo_low,
                uint16_t lo_high, uint8_t port);
int  db_find_sat(int16_t orbital_x10);        /* -1 if absent */
int  db_add_tp(uint8_t sat_idx, uint16_t freq_mhz, uint16_t sym_ksps,
               uint8_t pol, uint8_t dvbs2);
int  db_find_tp(uint8_t sat_idx, uint16_t freq_mhz, uint8_t pol);
int  db_add_channel(const channel_record_t *ch);
int  db_find_channel_by_service(uint16_t service_id);
int  db_next_channel(int cur, int dir);       /* skips locked/radio per flags   */
void db_sort_channels(void);

#endif /* FLASH_DB_H */
