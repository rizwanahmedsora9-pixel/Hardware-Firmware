/* Hosted unit test for the database contract. Run by `make check`.
 *
 * It exercises the things that actually break on a real box: magic/CRC
 * rejection, ping-pong failover, and record bookkeeping. The flash underneath is
 * the RAM backend in hal_flash.c, so erase/program semantics (0xFF before write)
 * are still enforced. */
#include "app/flash_db.h"
#include "drivers/hal_flash.h"
#include "drivers/hal_ali3510c.h"
#include "os/libc_min.h"

static int g_fail;
#define CHECK(cond) do { if (!(cond)) { hal_printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); g_fail++; } } while (0)

int main(void)
{
    flash_init();
    CHECK(sizeof(user_database_t) < 0xF000);

    /* 1. no banks -> factory */
    CHECK(db_init() == 0);
    CHECK(g_db.magic == USERDB_MAGIC);
    CHECK(g_db.num_sats == 3);
    CHECK(g_db.num_tps == 0);
    CHECK(db_find_sat(380) == 0);
    CHECK(db_find_sat(1055) == 1);
    CHECK(db_find_sat(950) == 2);

    /* 2. save/load round trip through the emulated NOR */
    CHECK(db_save() == 0);
    memset(&g_db, 0, sizeof g_db);
    CHECK(db_init() == 0);
    CHECK(g_db.num_sats == 3);
    CHECK(strcmp(g_db.sats[0].name, "Paksat 1R") == 0);
    CHECK(g_db.sats[2].lo_high_mhz == 10600);

    /* 3. content edits survive */
    CHECK(db_add_tp(0, 3727, 27500, 0, 1) == 0);
    channel_record_t ch;
    memset(&ch, 0, sizeof ch);
    memcpy(ch.name, "PTV News", 9);
    ch.tp_idx = 0; ch.service_id = 0x0001; ch.video_pid = 0x0200;
    ch.audio_pid = 0x028A; ch.pcr_pid = 0x01FF; ch.video_type = 0x1B;
    ch.audio_type = 0x03;
    CHECK(db_add_channel(&ch) == 0);
    CHECK(db_add_channel(&ch) < 0);          /* duplicate service id */
    CHECK(db_save() == 0);

    memset(&g_db, 0, sizeof g_db);
    CHECK(db_init() == 0);
    CHECK(g_db.num_tps == 1 && g_db.num_channels == 1);
    CHECK(strcmp(g_db.channels[0].name, "PTV News") == 0);

    /* 4. corrupt the newest bank -> the older one must win, not "repair" */
    user_database_t bad;
    flash_read(PART_USERDB_A, &bad, sizeof bad);
    CHECK(db_validate(&bad));
    bad.crc32 ^= 0xDEADBEEFu;
    flash_erase_sector(PART_USERDB_A);
    flash_program(PART_USERDB_A, &bad, (sizeof bad + FLASH_PAGE_SIZE - 1) & ~(FLASH_PAGE_SIZE - 1));
    CHECK(!db_validate(&bad));
    CHECK(db_init() == 0);
    CHECK(g_db.num_sats == 3);               /* fell back to bank B */

    /* 5. both banks corrupt -> factory, never a half-written DB */
    memset(&bad, 0, sizeof bad);
    flash_erase_sector(PART_USERDB_B);
    flash_program(PART_USERDB_B, &bad, (sizeof bad + FLASH_PAGE_SIZE - 1) & ~(FLASH_PAGE_SIZE - 1));
    CHECK(db_init() == 0);
    CHECK(g_db.num_sats == 3 && g_db.num_channels == 0);
    CHECK(g_db.flags & DB_FLAG_FACTORY);

    /* 6. channel navigation wraps and skips locked entries */
    g_db.num_channels = 3;
    memset(g_db.channels, 0, sizeof g_db.channels[0] * 3);
    g_db.channels[0].service_id = 1;
    g_db.channels[1].service_id = 2; g_db.channels[1].flags = CH_FLAG_LOCKED;
    g_db.channels[2].service_id = 3;
    CHECK(db_next_channel(0, 1) == 2);
    CHECK(db_next_channel(2, 1) == 0);
    CHECK(db_next_channel(0, -1) == 2);
    CHECK(db_next_channel(2, -1) == 0);

    /* 7. sorting is stable on (tp, service) */
    g_db.num_channels = 3;
    g_db.channels[0].tp_idx = 1; g_db.channels[0].service_id = 9;
    g_db.channels[1].tp_idx = 0; g_db.channels[1].service_id = 5;
    g_db.channels[2].tp_idx = 1; g_db.channels[2].service_id = 3;
    db_sort_channels();
    CHECK(g_db.channels[0].service_id == 5);
    CHECK(g_db.channels[1].service_id == 3);
    CHECK(g_db.channels[2].service_id == 9);

    hal_printf("%s: %d failure(s), sizeof(db) = %u bytes\n",
               g_fail ? "FAILED" : "PASS", g_fail, (unsigned)sizeof(user_database_t));
    return g_fail ? 1 : 0;
}
