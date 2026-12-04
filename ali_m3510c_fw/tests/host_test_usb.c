/* Hosted tests for the USB paths: database backup/restore and firmware upgrade.
 *
 * The transport is a RAM "USB stick" implementing usb_backup_io_t, so the file
 * formats, the CRC checks and the partition guards are exercised for real.
 */
#include "app/usb_db_backup.h"
#include "app/usb_ota_upgrade.h"
#include "app/flash_db.h"
#include "drivers/hal_flash.h"
#include "drivers/hal_ali3510c.h"
#include "os/libc_min.h"

static int g_fail;
#define CHECK(c) do { if (!(c)) { hal_printf("FAIL %d %s\n", __LINE__, #c); g_fail++; } } while (0)

/* ---- RAM "USB stick" ---- */
#define DISK_CAP (64u * 1024u)
static uint8_t  g_disk[DISK_CAP];
static uint32_t g_disk_len;
static uint32_t g_pos;
static int      g_open;
static char     g_disk_name[32];

static int io_open_read(const char *name, uint32_t *size_out)
{
    if (!g_disk_len || strcmp(name, g_disk_name) != 0) return -1;   /* file absent */
    if (size_out) *size_out = g_disk_len;
    g_pos = 0;
    g_open = 1;
    return 0;
}
static int io_read(void *buf, uint32_t len)
{
    if (!g_open || g_pos + len > g_disk_len) return -1;
    memcpy(buf, g_disk + g_pos, len);
    g_pos += len;
    return 0;
}
static int io_open_write(const char *name, uint32_t size)
{
    if (size > DISK_CAP) return -1;
    strncpy(g_disk_name, name, sizeof g_disk_name - 1);
    g_disk_name[sizeof g_disk_name - 1] = '\0';
    g_disk_len = 0;
    g_pos = 0;
    g_open = 1;
    (void)size;
    return 0;
}
static int io_write(const void *buf, uint32_t len)
{
    if (!g_open || g_pos + len > DISK_CAP) return -1;
    memcpy(g_disk + g_pos, buf, len);
    g_pos += len;
    if (g_pos > g_disk_len) g_disk_len = g_pos;
    return 0;
}
static int io_close(void) { g_open = 0; return 0; }
static int io_list(int index, char *name, size_t cap, uint32_t *size)
{
    if (index != 0 || !g_disk_len) return -1;
    snprintf(name, cap, "%s", g_disk_name);
    if (size) *size = g_disk_len;
    return 0;
}

static const usb_backup_io_t g_io = {
    io_open_read, io_read, io_open_write, io_write, io_close, io_list
};

/* Build the same container pack_fw.py writes. */
static uint32_t make_ota(uint8_t *out, const uint8_t *payload, uint32_t len, uint32_t version)
{
    memset(out, 0, OTA_HDR_LEN);
    memcpy(out, OTA_MAGIC, 8);
    uint32_t crc = crc32_ieee(payload, len, 0);
    out[8] = (uint8_t)version;                       /* little-endian, host order */
    memcpy(out + 12, &len, 4);
    memcpy(out + 16, &crc, 4);
    uint32_t date = 20261204u;
    memcpy(out + 20, &date, 4);
    uint32_t hcrc = crc32_ieee(out, offsetof(ota_header_t, header_crc), 0);
    memcpy(out + 24, &hcrc, 4);
    memcpy(out + OTA_HDR_LEN, payload, len);
    return OTA_HDR_LEN + len;
}

static void put_disk(const char *name, const uint8_t *data, uint32_t len)
{
    strncpy(g_disk_name, name, sizeof g_disk_name - 1);
    memcpy(g_disk, data, len);
    g_disk_len = len;
    g_pos = 0;
    g_open = 0;
}

int main(void)
{
    flash_init();
    usb_backup_set_io(&g_io);
    CHECK(usb_backup_available());

    db_init();
    CHECK(db_save() == 0);

    /* --- backup / restore ------------------------------------------------ */
    CHECK(usb_backup_export(NULL, 1764800000u) == 0);
    CHECK(g_disk_len == USB_BACKUP_HDR_LEN + sizeof(user_database_t));
    CHECK(usb_backup_check(NULL) == 0);

    /* one flipped byte must be caught twice: payload CRC and database CRC */
    g_disk[USB_BACKUP_HDR_LEN + 100] ^= 0xFF;
    CHECK(usb_backup_check(NULL) == -6);

    CHECK(usb_backup_export(NULL, 1764800000u) == 0);
    db_factory_defaults();
    g_db.num_sats = 0;                       /* wipe in RAM to prove import works */
    CHECK(usb_backup_import(NULL) == 0);
    CHECK(g_db.num_sats == 3);
    CHECK(strcmp(g_db.sats[0].name, "Paksat 1R") == 0);

    /* --- firmware image validation --------------------------------------- */
    static uint8_t payload[8192];
    for (uint32_t i = 0; i < sizeof payload; i++) payload[i] = (uint8_t)(i * 7u);
    static uint8_t container[OTA_HDR_LEN + sizeof payload];

    uint32_t n = make_ota(container, payload, sizeof payload, 3);
    put_disk("FIRMWARE.BIN", container, n);
    CHECK(ota_check("FIRMWARE.BIN") == 0);

    /* wrong magic */
    container[0] = 'X';
    put_disk("FIRMWARE.BIN", container, n);
    CHECK(ota_check("FIRMWARE.BIN") == -4);
    container[0] = 'A';

    /* payload corruption */
    container[OTA_HDR_LEN + 10] ^= 0x01;
    put_disk("FIRMWARE.BIN", container, n);
    CHECK(ota_check("FIRMWARE.BIN") == -4);
    container[OTA_HDR_LEN + 10] ^= 0x01;

    /* good image again, then actually write it to the emulated NOR */
    put_disk("FIRMWARE.BIN", container, n);
    CHECK(ota_apply("FIRMWARE.BIN", OTA_PART_MAINCODE, 0) == 0);
    CHECK(flash_crc32(PART_MAINCODE, sizeof payload) == crc32_ieee(payload, sizeof payload, 0));

    /* the bootloader must be untouched by an upgrade */
    uint8_t boot[16];
    CHECK(flash_read(0, boot, sizeof boot) == 0);
    int erased = 1;
    for (uint32_t i = 0; i < sizeof boot; i++) if (boot[i] != 0xFF) erased = 0;
    CHECK(erased);

    /* an image larger than the partition is refused, not truncated */
    static uint8_t huge_hdr[OTA_HDR_LEN];
    uint32_t too_big = PART_MAINCODE_SIZE + 1u;
    memset(huge_hdr, 0, sizeof huge_hdr);
    memcpy(huge_hdr, OTA_MAGIC, 8);
    memcpy(huge_hdr + 12, &too_big, 4);
    uint32_t hcrc = crc32_ieee(huge_hdr, offsetof(ota_header_t, header_crc), 0);
    memcpy(huge_hdr + 24, &hcrc, 4);
    put_disk("FIRMWARE.BIN", huge_hdr, sizeof huge_hdr);
    CHECK(ota_apply("FIRMWARE.BIN", OTA_PART_MAINCODE, 0) == -3);

    /* partition ranges never reach into the bootloader */
    uint32_t off = 0, max = 0;
    CHECK(ota_part_range(OTA_PART_MAINCODE, &off, &max) == 0);
    CHECK(off == PART_MAINCODE && max == PART_MAINCODE_SIZE);
    CHECK(ota_part_range((ota_part_t)99, &off, &max) != 0);

    hal_printf("%s: %d failure(s)\n", g_fail ? "FAILED" : "PASS", g_fail);
    return g_fail ? 1 : 0;
}
