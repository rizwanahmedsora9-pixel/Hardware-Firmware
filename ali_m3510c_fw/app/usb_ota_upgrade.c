#include "app/usb_ota_upgrade.h"
#include "app/usb_db_backup.h"
#include "drivers/hal_flash.h"
#include "drivers/hal_ali3510c.h"
#include "os/libc_min.h"

static int part_lookup(ota_part_t part, uint32_t *off, uint32_t *len, uint32_t *max)
{
    switch (part) {
    case OTA_PART_MAINCODE:
        *off = PART_MAINCODE; *len = PART_MAINCODE_SIZE; *max = PART_MAINCODE_SIZE; break;
    case OTA_PART_LOGO:
        *off = PART_LOGO; *len = PART_LOGO_SIZE; *max = PART_LOGO_SIZE; break;
    case OTA_PART_DEFAULTDB:
        *off = PART_DEFAULTDB; *len = PART_DEFAULTDB_SIZE; *max = PART_DEFAULTDB_SIZE; break;
    default:
        return -1;
    }
    /* Belt and braces: the bootloader reservation is checked here as well as at
     * the call site, because this is the function that decides addresses. */
    if (*off < (PART_MAINCODE)) return -2;
    if (*off + *len > FLASH_TOTAL_SIZE) return -3;
    if (*off < PART_MAINCODE + 0x20000u && part != OTA_PART_MAINCODE) return -4;
    return 0;
}

int ota_part_range(ota_part_t part, uint32_t *off, uint32_t *max_len)
{
    uint32_t o, l, m;
    if (!off || !max_len) return -1;
    if (part_lookup(part, &o, &l, &m) != 0) return -2;
    *off = o;
    *max_len = m;
    return 0;
}

const char *ota_part_name(ota_part_t part)
{
    switch (part) {
    case OTA_PART_MAINCODE:  return "maincode";
    case OTA_PART_LOGO:      return "logo";
    case OTA_PART_DEFAULTDB: return "defaultdb";
    default: return "?";
    }
}

static int read_header(const char *name, ota_header_t *h, uint32_t *file_size)
{
    if (!usb_backup_available()) return -1;
    const usb_backup_io_t *bus = usb_backup_io();
    if (!bus) return -1;

    uint32_t size = 0;
    if (bus->open_read(name, &size) != 0) return -2;
    if (bus->read(h, sizeof *h) != 0) { bus->close(); return -3; }
    if (file_size) *file_size = size;
    return 0;
}

int ota_check(const char *name)
{
    ota_header_t h;
    uint32_t size = 0;
    int r = read_header(name ? name : "FIRMWARE.BIN", &h, &size);
    if (r != 0) return r;

    const usb_backup_io_t *bus = usb_backup_io();
    if (!bus) return -1;

    int ok = 1;
    if (memcmp(h.magic, OTA_MAGIC, 8) != 0) ok = 0;
    if (h.payload_len == 0 || h.payload_len > OTA_MAX_IMAGE) ok = 0;
    if (h.header_crc != crc32_ieee(&h, offsetof(ota_header_t, header_crc), 0)) ok = 0;
    if (size != OTA_HDR_LEN + h.payload_len) ok = 0;

    /* Stream the payload through CRC32 without holding it in RAM: 3.5 MiB will
     * not fit in the 1.7 MiB of DRAM we can spare here. */
    if (ok) {
        uint8_t buf[512];
        uint32_t left = h.payload_len;
        uint32_t crc = 0;
        while (left) {
            uint32_t n = left > sizeof buf ? (uint32_t)sizeof buf : left;
            if (bus->read(buf, n) != 0) { ok = 0; break; }
            crc = crc32_ieee(buf, n, crc);
            left -= n;
        }
        if (ok && crc != h.payload_crc) {
            /* One convention only: zlib/IEEE CRC32, which is what pack_fw.py
             * writes and what the tools can verify on a PC. */
            hal_printf("[ota] CRC mismatch: file 0x%08X computed 0x%08X\n",
                       (unsigned)h.payload_crc, (unsigned)crc);
            ok = 0;
        }
    }
    bus->close();
    return ok ? 0 : -4;
}

int ota_apply(const char *name, ota_part_t part, ota_progress_fn progress)
{
    uint32_t off, max;
    if (ota_part_range(part, &off, &max) != 0) return -1;

    ota_header_t h;
    uint32_t size = 0;
    int r = read_header(name ? name : "FIRMWARE.BIN", &h, &size);
    if (r != 0) return r;

    const usb_backup_io_t *bus = usb_backup_io();
    if (!bus) return -1;

    if (memcmp(h.magic, OTA_MAGIC, 8) != 0) { bus->close(); return -2; }
    if (h.payload_len > max) {
        hal_printf("[ota] image %u bytes does not fit %s (%u)\n",
                   (unsigned)h.payload_len, ota_part_name(part), (unsigned)max);
        bus->close();
        return -3;
    }
    if (progress) progress(5, "erasing");

    uint32_t sectors = (h.payload_len + FLASH_SECTOR_SIZE - 1u) / FLASH_SECTOR_SIZE;
    for (uint32_t s = 0; s < sectors; s++) {
        if (flash_erase_sector(off + s * FLASH_SECTOR_SIZE) != 0) { bus->close(); return -4; }
    }
    if (progress) progress(10, "writing");

    uint8_t page[FLASH_PAGE_SIZE];
    uint32_t written = 0;
    while (written < h.payload_len) {
        uint32_t n = h.payload_len - written;
        if (n > FLASH_PAGE_SIZE) n = FLASH_PAGE_SIZE;
        memset(page, 0xFF, sizeof page);
        if (bus->read(page, n) != 0) { bus->close(); return -5; }
        if (flash_program(off + written, page, FLASH_PAGE_SIZE) != 0) { bus->close(); return -6; }
        written += n;
        if (progress) progress((int)(10 + (written * 85u) / h.payload_len), "writing");
        if ((written % (64u * 1024u)) == 0) hal_printf("[ota] %u / %u KiB\n",
                                                       (unsigned)(written / 1024u),
                                                       (unsigned)(h.payload_len / 1024u));
    }
    bus->close();

    if (progress) progress(96, "verifying");
    {
        uint8_t buf[512];
        uint32_t crc = 0, left = h.payload_len, pos = 0;
        while (left) {
            uint32_t n = left > sizeof buf ? (uint32_t)sizeof buf : left;
            if (flash_read(off + pos, buf, n) != 0) return -7;
            crc = crc32_ieee(buf, n, crc);
            pos += n; left -= n;
        }
        if (crc != h.payload_crc) {
            hal_printf("[ota] read-back CRC 0x%08X != file 0x%08X\n",
                       (unsigned)crc, (unsigned)h.payload_crc);
            return -8;
        }
    }
    if (progress) progress(100, "done");
    hal_printf("[ota] %s written: %u bytes at 0x%06X\n",
               ota_part_name(part), (unsigned)h.payload_len, (unsigned)off);
    return 0;
}
