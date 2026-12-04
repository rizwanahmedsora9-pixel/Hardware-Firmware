/* USB backup/restore of the user database.
 *
 * This module owns the *file format* and the validation; the USB host stack owns
 * the transport. The two meet at usb_backup_io_t, so the same code works with a
 * FAT driver, a raw-sector writer or the hosted test shim in tests/.
 *
 * File format (little-endian, 32-byte header + payload + CRC):
 *   0  "ALIDB\0\0\0"    8   magic
 *   8  u32 version      12  u8[4] reserved
 *   16 u32 payload len  20  u32 payload crc32 (IEEE)
 *   24 u32 unix time    28  u32 header crc32 (IEEE over bytes 0..27)
 *   32 payload ...
 */
#ifndef USB_DB_BACKUP_H
#define USB_DB_BACKUP_H

#include <stdint.h>
#include <stddef.h>

#define USB_BACKUP_MAGIC    "ALIDB\0\0\0"   /* exactly 8 bytes, NUL padded */
#define USB_BACKUP_VERSION  1u
#define USB_BACKUP_HDR_LEN  32u
#define USB_BACKUP_NAME     "USERDB.BIN"

typedef struct {
    int  (*open_read)(const char *name, uint32_t *size_out);
    int  (*read)(void *buf, uint32_t len);
    int  (*open_write)(const char *name, uint32_t size);
    int  (*write)(const void *buf, uint32_t len);
    int  (*close)(void);
    int  (*list)(int index, char *name, size_t cap, uint32_t *size);
} usb_backup_io_t;

void usb_backup_set_io(const usb_backup_io_t *io);
const usb_backup_io_t *usb_backup_io(void);   /* NULL when no transport is bound */
int  usb_backup_available(void);
int  usb_backup_export(const char *name, uint32_t unix_time);
int  usb_backup_import(const char *name);          /* 0 = applied */
int  usb_backup_check(const char *name);           /* validate only */
int  usb_backup_list(char *out, size_t cap, int max_entries);

#endif /* USB_DB_BACKUP_H */
