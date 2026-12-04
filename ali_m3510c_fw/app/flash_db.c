/* User-database persistence across the two 64 KiB banks at 0x3E0000 / 0x3F0000.
 *
 * Write policy (this is the part that loses people's channel lists when it is
 * done naively):
 *   1. never write the bank we booted from;
 *   2. erase -> program -> read back -> compare CRC before the seq number is
 *      allowed to advance, so a power cut mid-write leaves the old bank intact
 *      and still the winner;
 *   3. treat "no valid bank" as factory, never as "repair in place".
 *
 * seq wraps: comparison is signed-difference, which stays correct across a
 * 2^32 wrap as long as the two banks are within half a range of each other. */
#include "app/flash_db.h"
#include "drivers/hal_flash.h"
#include "drivers/hal_ali3510c.h"
#include "os/libc_min.h"

user_database_t g_db;
static uint32_t s_active_off = PART_USERDB_A;
static uint32_t s_next_seq = 1;

static const uint32_t k_banks[2] = { PART_USERDB_A, PART_USERDB_B };

static void zero_records(user_database_t *db)
{
    memset(db->sats, 0, sizeof db->sats);
    memset(db->tps, 0, sizeof db->tps);
    memset(db->channels, 0, sizeof db->channels);
}

static void copy_name(char *dst, const char *src, size_t cap)
{
    size_t i = 0;
    if (src) { for (; i + 1 < cap && src[i]; i++) dst[i] = src[i]; }
    for (; i < cap; i++) dst[i] = '\0';
}

uint32_t db_checksum(const user_database_t *db)
{
    if (!db) return 0;
    return crc32_ieee(db, offsetof(user_database_t, crc32), 0);
}

int db_validate(const user_database_t *db)
{
    if (!db) return 0;
    if (db->magic != USERDB_MAGIC) return 0;
    if (db->version != USERDB_VERSION && db->version != 1) return 0;
    if (db->num_sats > MAX_SATS) return 0;
    if (db->num_tps > MAX_TPS) return 0;
    if (db->num_channels > MAX_CHANNELS) return 0;
    if (db->num_tps && db->num_sats == 0) return 0;
    for (uint16_t i = 0; i < db->num_tps; i++)
        if (db->tps[i].sat_idx >= db->num_sats) return 0;
    for (uint16_t i = 0; i < db->num_channels; i++)
        if (db->channels[i].tp_idx >= db->num_tps) return 0;
    return db->crc32 == db_checksum(db);
}

int db_factory_defaults(void)
{
    memset(&g_db, 0, sizeof g_db);
    g_db.magic = USERDB_MAGIC;
    g_db.seq = s_next_seq++;
    g_db.version = USERDB_VERSION;
    g_db.flags = DB_FLAG_FACTORY;
    memset(g_db.pin, 0, sizeof g_db.pin);       /* 0000 = no parental lock */
    zero_records(&g_db);

    /* Satellites only: no transponder list is invented here on purpose. A factory
     * database that ships made-up frequencies wastes the user's first scan and
     * looks authoritative when it is not. Positions and LOs are the real ones. */
    db_add_sat("Paksat 1R",   380, 5150, 5150, 0);   /* 38.0 E, C band */
    db_add_sat("AsiaSat 7",  1055, 5150, 5150, 1);   /* 105.5 E, C band */
    db_add_sat("NSS 6/SES 8", 950, 9750, 10600, 2);  /* 95.0 E, Ku band */

    g_db.crc32 = db_checksum(&g_db);
    return 0;
}

int db_init(void)
{
    int have = 0;
    user_database_t best;
    uint32_t best_off = PART_USERDB_A;
    uint32_t best_seq = 0;

    memset(&best, 0, sizeof best);

    for (int i = 0; i < 2; i++) {
        user_database_t tmp;
        if (flash_read(k_banks[i], &tmp, sizeof tmp) != 0) continue;
        if (!db_validate(&tmp)) continue;
        if (!have || (int32_t)(tmp.seq - best_seq) > 0) {
            best = tmp;
            best_seq = tmp.seq;
            best_off = k_banks[i];
            have = 1;
        }
    }

    if (!have) {
        hal_printf("[db] no valid bank, loading factory defaults\n");
        db_factory_defaults();
        s_active_off = PART_USERDB_B;      /* so the first save goes to A */
        return 0;
    }

    g_db = best;
    s_active_off = best_off;
    s_next_seq = best_seq + 1;
    hal_printf("[db] bank %s seq %u: %u sats, %u tps, %u channels\n",
               (best_off == PART_USERDB_A) ? "A" : "B",
               (unsigned)best_seq, (unsigned)g_db.num_sats,
               (unsigned)g_db.num_tps, (unsigned)g_db.num_channels);
    return 0;
}

int db_save(void)
{
    uint32_t target = (s_active_off == PART_USERDB_A) ? PART_USERDB_B : PART_USERDB_A;

    g_db.magic = USERDB_MAGIC;
    g_db.version = USERDB_VERSION;
    g_db.seq = s_next_seq;
    g_db.crc32 = db_checksum(&g_db);

    if (flash_erase_sector(target) != 0) { hal_printf("[db] erase failed\n"); return -1; }

    const uint8_t *src = (const uint8_t *)&g_db;
    for (uint32_t done = 0; done < sizeof g_db; done += FLASH_PAGE_SIZE) {
        uint32_t chunk = sizeof g_db - done;
        if (chunk > FLASH_PAGE_SIZE) chunk = FLASH_PAGE_SIZE;
        uint8_t page[FLASH_PAGE_SIZE];
        memcpy(page, src + done, chunk);
        if (chunk < FLASH_PAGE_SIZE) memset(page + chunk, 0xFF, FLASH_PAGE_SIZE - chunk);
        if (flash_program(target + done, page, FLASH_PAGE_SIZE) != 0) {
            hal_printf("[db] program failed at +0x%X\n", (unsigned)done);
            return -2;
        }
    }

    user_database_t verify;
    if (flash_read(target, &verify, sizeof verify) != 0 || !db_validate(&verify)) {
        hal_printf("[db] read-back invalid, keeping old bank\n");
        return -3;
    }

    s_active_off = target;
    s_next_seq++;
    hal_printf("[db] saved to %s seq %u\n",
               (target == PART_USERDB_A) ? "A" : "B", (unsigned)g_db.seq);
    return 0;
}

/* --- record helpers ------------------------------------------------------ */

int db_add_sat(const char *name, int16_t orbital_x10, uint16_t lo_low,
               uint16_t lo_high, uint8_t port)
{
    if (g_db.num_sats >= MAX_SATS) return -1;
    if (db_find_sat(orbital_x10) >= 0) return -2;

    sat_record_t *s = &g_db.sats[g_db.num_sats];
    memset(s, 0, sizeof *s);
    copy_name(s->name, name, SAT_NAME_LEN);
    s->orbital_x10 = orbital_x10;
    s->lo_low_mhz = lo_low;
    s->lo_high_mhz = lo_high;
    s->diseqc_port = port;
    if (lo_high && lo_high != lo_low) s->flags |= SAT_FLAG_22K;
    return (int)g_db.num_sats++;
}

int db_find_sat(int16_t orbital_x10)
{
    for (uint16_t i = 0; i < g_db.num_sats; i++)
        if (g_db.sats[i].orbital_x10 == orbital_x10) return (int)i;
    return -1;
}

int db_add_tp(uint8_t sat_idx, uint16_t freq_mhz, uint16_t sym_ksps,
              uint8_t pol, uint8_t dvbs2)
{
    if (g_db.num_tps >= MAX_TPS) return -1;
    if (sat_idx >= g_db.num_sats) return -2;
    if (db_find_tp(sat_idx, freq_mhz, pol) >= 0) return -3;

    tp_record_t *t = &g_db.tps[g_db.num_tps];
    t->freq_mhz = freq_mhz;
    t->sym_ksps = sym_ksps;
    t->sat_idx = sat_idx;
    t->pol = pol;
    t->dvbs2 = dvbs2;
    t->flags = TP_FLAG_LOCKED;
    return (int)g_db.num_tps++;
}

int db_find_tp(uint8_t sat_idx, uint16_t freq_mhz, uint8_t pol)
{
    for (uint16_t i = 0; i < g_db.num_tps; i++) {
        const tp_record_t *t = &g_db.tps[i];
        if (t->sat_idx == sat_idx && t->freq_mhz == freq_mhz && t->pol == pol)
            return (int)i;
    }
    return -1;
}

int db_add_channel(const channel_record_t *ch)
{
    if (!ch) return -1;
    if (g_db.num_channels >= MAX_CHANNELS) return -2;
    if (ch->tp_idx >= g_db.num_tps) return -3;
    if (db_find_channel_by_service(ch->service_id) >= 0) return -4;

    g_db.channels[g_db.num_channels] = *ch;
    return (int)g_db.num_channels++;
}

int db_find_channel_by_service(uint16_t service_id)
{
    for (uint16_t i = 0; i < g_db.num_channels; i++)
        if (g_db.channels[i].service_id == service_id) return (int)i;
    return -1;
}

void db_sort_channels(void)
{
    /* Insertion sort on a 40-byte record, in place: at 1000 entries this is
     * ~500k byte moves worst case, a few milliseconds, and it needs no 40 KiB
     * scratch buffer on a 1.7 MiB stack. */
    for (uint16_t i = 1; i < g_db.num_channels; i++) {
        channel_record_t key = g_db.channels[i];
        uint16_t j = i;
        while (j > 0) {
            const channel_record_t *prev = &g_db.channels[j - 1];
            int less = (prev->tp_idx < key.tp_idx) ||
                       (prev->tp_idx == key.tp_idx && prev->service_id <= key.service_id);
            if (less) break;
            g_db.channels[j] = g_db.channels[j - 1];
            j--;
        }
        g_db.channels[j] = key;
    }
}

int db_next_channel(int cur, int dir)
{
    uint16_t n = g_db.num_channels;
    if (n == 0) return -1;
    if (dir == 0) dir = 1;

    int idx = cur;
    for (uint16_t guard = 0; guard < n; guard++) {
        idx += (dir > 0) ? 1 : -1;
        if (idx < 0) idx = (int)n - 1;
        if (idx >= (int)n) idx = 0;
        if (g_db.channels[idx].flags & CH_FLAG_LOCKED) continue;   /* parental */
        return idx;
    }
    return cur;    /* everything is locked: stay put rather than show nothing */
}
