/* USB firmware upgrade: image validation and a careful partition writer.
 *
 * The rule that matters: this code will not, under any circumstances, erase
 * anything that overlaps the bootloader at 0x000000-0x01FFFF. A receiver with a
 * good bootloader can always be recovered over the serial loader; one without
 * needs a programmer clip. Every other safety property follows from that.
 */
#ifndef USB_OTA_UPGRADE_H
#define USB_OTA_UPGRADE_H

#include <stdint.h>

#define OTA_MAGIC           "ALIFW01"
#define OTA_HDR_LEN         36u
#define OTA_MAX_IMAGE       (4u * 1024u * 1024u)

typedef enum {
    OTA_PART_MAINCODE = 0,
    OTA_PART_LOGO     = 1,
    OTA_PART_DEFAULTDB = 2,
} ota_part_t;

typedef struct __attribute__((packed)) {
    char     magic[8];
    uint32_t version;
    uint32_t payload_len;
    uint32_t payload_crc;
    uint32_t build_date;            /* YYYYMMDD as a number, e.g. 20261204 */
    uint32_t header_crc;
    uint8_t  reserved[8];
} ota_header_t;

typedef char ota_hdr_size_check[(sizeof(ota_header_t) == OTA_HDR_LEN) ? 1 : -1];

typedef void (*ota_progress_fn)(int pct, const char *stage);

int  ota_check(const char *name);
int  ota_apply(const char *name, ota_part_t part, ota_progress_fn progress);
int  ota_part_range(ota_part_t part, uint32_t *off, uint32_t *max_len);
const char *ota_part_name(ota_part_t part);

#endif /* USB_OTA_UPGRADE_H */
