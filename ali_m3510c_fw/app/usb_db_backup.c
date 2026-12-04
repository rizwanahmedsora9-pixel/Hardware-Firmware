#include "app/usb_db_backup.h"
#include "app/flash_db.h"
#include "drivers/hal_ali3510c.h"
#include "os/libc_min.h"

static const usb_backup_io_t *s_io;

typedef struct __attribute__((packed)) {
    char     magic[8];
    uint32_t version;
    uint8_t  reserved[4];
    uint32_t payload_len;
    uint32_t payload_crc;
    uint32_t unix_time;
    uint32_t header_crc;
} backup_header_t;

typedef char backup_hdr_size_check[(sizeof(backup_header_t) == USB_BACKUP_HDR_LEN) ? 1 : -1];

void usb_backup_set_io(const usb_backup_io_t *io) { s_io = io; }
const usb_backup_io_t *usb_backup_io(void) { return s_io; }

int usb_backup_available(void)
{
    return (s_io && s_io->open_read && s_io->read && s_io->close &&
            s_io->open_write && s_io->write) ? 1 : 0;
}

static void fill_header(backup_header_t *h, uint32_t payload_len, uint32_t crc, uint32_t t)
{
    memset(h, 0, sizeof *h);
    memcpy(h->magic, USB_BACKUP_MAGIC, 8);
    h->version = USB_BACKUP_VERSION;
    h->payload_len = payload_len;
    h->payload_crc = crc;
    h->unix_time = t;
    h->header_crc = crc32_ieee(h, offsetof(backup_header_t, header_crc), 0);
}

static int header_ok(const backup_header_t *h)
{
    if (memcmp(h->magic, USB_BACKUP_MAGIC, 8) != 0) return 0;
    if (h->version > USB_BACKUP_VERSION) return 0;      /* newer than we know */
    if (h->payload_len != sizeof(user_database_t)) return 0;
    if (h->header_crc != crc32_ieee(h, offsetof(backup_header_t, header_crc), 0)) return 0;
    return 1;
}

int usb_backup_export(const char *name, uint32_t unix_time)
{
    if (!usb_backup_available()) return -1;
    const char *file = name ? name : USB_BACKUP_NAME;

    g_db.magic = USERDB_MAGIC;
    g_db.version = USERDB_VERSION;
    g_db.crc32 = db_checksum(&g_db);

    /* Two independent checks travel in the file: the database's own CRC (which
     * covers its meaningful fields) and a CRC over the whole blob (which catches
     * damage to the padding and to the CRC field itself). */
    backup_header_t h;
    fill_header(&h, (uint32_t)sizeof g_db, crc32_ieee(&g_db, sizeof g_db, 0), unix_time);

    if (s_io->open_write(file, USB_BACKUP_HDR_LEN + (uint32_t)sizeof g_db) != 0) return -2;
    if (s_io->write(&h, sizeof h) != 0 || s_io->write(&g_db, sizeof g_db) != 0) {
        s_io->close();
        return -3;
    }
    s_io->close();
    hal_printf("[usb] exported %u bytes to %s\n",
               (unsigned)(USB_BACKUP_HDR_LEN + sizeof g_db), file);
    return 0;
}

int usb_backup_check(const char *name)
{
    if (!usb_backup_available()) return -1;
    const char *file = name ? name : USB_BACKUP_NAME;

    uint32_t size = 0;
    if (s_io->open_read(file, &size) != 0) return -2;
    if (size != USB_BACKUP_HDR_LEN + sizeof(user_database_t)) {
        s_io->close();
        return -3;
    }
    backup_header_t h;
    if (s_io->read(&h, sizeof h) != 0 || !header_ok(&h)) { s_io->close(); return -4; }

    user_database_t tmp;
    if (s_io->read(&tmp, sizeof tmp) != 0) { s_io->close(); return -5; }
    s_io->close();

    if (crc32_ieee(&tmp, sizeof tmp, 0) != h.payload_crc) return -6;
    if (!db_validate(&tmp)) return -7;
    return 0;
}

int usb_backup_import(const char *name)
{
    int r = usb_backup_check(name);
    if (r != 0) {
        hal_printf("[usb] backup file rejected (err %d)\n", r);
        return r;
    }

    const char *file = name ? name : USB_BACKUP_NAME;
    uint32_t size = 0;
    if (s_io->open_read(file, &size) != 0) return -2;
    backup_header_t h;
    user_database_t tmp;
    int ok = (s_io->read(&h, sizeof h) == 0) && (s_io->read(&tmp, sizeof tmp) == 0);
    s_io->close();
    if (!ok) return -5;

    /* Adopt the imported database as the *newer* bank so a power cut between the
     * import and the next save cannot resurrect the old list. */
    tmp.seq = g_db.seq + 1;
    tmp.magic = USERDB_MAGIC;
    tmp.version = USERDB_VERSION;
    tmp.crc32 = db_checksum(&tmp);
    g_db = tmp;
    return db_save();
}

int usb_backup_list(char *out, size_t cap, int max_entries)
{
    if (!usb_backup_available() || !s_io->list || !out) return -1;
    size_t used = 0;
    int n = 0;
    char name[64];
    uint32_t size;
    while (n < max_entries && s_io->list(n, name, sizeof name, &size) == 0) {
        int w = snprintf(out + used, cap - used, "%-24s %8u\n", name, (unsigned)size);
        if (w <= 0 || (size_t)w >= cap - used) break;
        used += (size_t)w;
        n++;
    }
    return n;
}
