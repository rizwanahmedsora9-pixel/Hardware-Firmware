/* Validate an upgrade file with the firmware's OWN ota_check() / ota_apply().
 *
 * Every other host test builds its container in RAM and then validates it, which
 * proves the code agrees with itself. This one takes a file from disk -- the
 * artefact a customer would actually put on a USB stick -- so the two formats
 * stay distinguishable:
 *
 *   FIRMWARE.BIN          ALIFW01 container  -> ACCEPTED, payload written at 0x020000
 *   ali_m3510c_fw.bin     raw maincode       -> REJECTED (no header)
 *
 * Usage: test_ota_file FIRMWARE.BIN [raw-maincode.bin]
 * The raw file is optional; when given, it must be rejected.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "app/usb_ota_upgrade.h"
#include "app/usb_db_backup.h"
#include "app/flash_db.h"
#include "drivers/hal_flash.h"
#include "os/libc_min.h"

static FILE *g_f; static int g_open; static char g_name[64];
static int io_open_read(const char *n, uint32_t *sz){
    g_f = fopen(n, "rb"); if(!g_f) return -1;
    fseek(g_f,0,SEEK_END); *sz = (uint32_t)ftell(g_f); fseek(g_f,0,SEEK_SET);
    strncpy(g_name,n,63); g_open=1; return 0;}
static int io_read(void *b, uint32_t len){ if(!g_open||!g_f) return -1;
    return fread(b,1,len,g_f)==len?0:-1; }
static int io_open_write(const char *n, uint32_t s){(void)n;(void)s;return -1;}
static int io_write(const void *b, uint32_t l){(void)b;(void)l;return -1;}
static int io_close(void){ if(g_f){fclose(g_f);g_f=NULL;} g_open=0; return 0;}
static int io_list(int i,char *n,size_t c,uint32_t *s){(void)i;(void)n;(void)c;(void)s;return -1;}
static const usb_backup_io_t g_io={io_open_read,io_read,io_open_write,io_write,io_close,io_list};

/* Applying for real: write the container through ota_apply(), then read the
 * flash back and compare byte for byte. Also proves the bootloader region was
 * not touched -- the one property everything else depends on. */
static int apply_and_verify(const char *path)
{
    int fails = 0;
    static uint8_t back[0x40000];
    int r = ota_apply(path, OTA_PART_MAINCODE, NULL);
    printf("ota_apply(%s) = %d\n", path, r);
    if (r != 0) return 1;

    FILE *f = fopen(path, "rb");
    if (!f) return 1;
    fseek(f, 0, SEEK_END);
    long n = ftell(f) - OTA_HDR_LEN;
    fseek(f, OTA_HDR_LEN, SEEK_SET);
    static uint8_t payload[0x40000];
    if (n <= 0 || n > (long)sizeof payload || fread(payload, 1, (size_t)n, f) != (size_t)n) {
        fclose(f);
        printf("FAIL: cannot read payload\n");
        return 1;
    }
    fclose(f);

    if (flash_read(0x020000, back, (uint32_t)n) != 0) return 1;
    int same = memcmp(payload, back, (size_t)n) == 0;
    printf("readback at 0x020000: %s\n", same ? "identical" : "MISMATCH");
    if (!same) fails++;

    static uint8_t bl[0x20000];
    flash_read(0, bl, sizeof bl);
    int erased = 1;
    for (size_t i = 0; i < sizeof bl; i++) if (bl[i] != 0xFF) { erased = 0; break; }
    printf("bootloader 0x0..0x1FFFF: %s\n",
           erased ? "still erased, not written" : "MODIFIED");
    if (!erased) fails++;

    return fails;
}

int main(int argc, char **argv)
{
    int fails = 0;
    flash_init();
    usb_backup_set_io(&g_io);

    uint32_t off = 0, max = 0;
    if (ota_part_range(OTA_PART_MAINCODE, &off, &max) == 0)
        printf("target: maincode at 0x%06X, max %u bytes\n", off, max);

    if (argc < 2) { printf("usage: %s FIRMWARE.BIN [raw-maincode.bin]\n", argv[0]); return 2; }

    int r = ota_check(argv[1]);
    printf("ota_check(%s) = %d  %s\n", argv[1], r, r == 0 ? "ACCEPTED" : "REJECTED");
    if (r != 0) { printf("FAIL: the container must be accepted\n"); fails++; }

    if (argc > 2) {
        r = ota_check(argv[2]);
        printf("ota_check(%s) = %d  %s (must be rejected)\n", argv[2], r,
               r == 0 ? "ACCEPTED" : "REJECTED");
        if (r == 0) { printf("FAIL: a headerless maincode image must not pass\n"); fails++; }
    }

    if (fails == 0) fails += apply_and_verify(argv[1]);

    printf("%s: %d failure(s)\n", fails ? "FAIL" : "PASS", fails);
    return fails ? 1 : 0;
}
