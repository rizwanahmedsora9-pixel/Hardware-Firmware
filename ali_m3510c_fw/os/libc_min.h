/* Minimal freestanding string/format library.
 * There is no libc: stdio.h, stdlib.h and malloc/free are forbidden by design.
 * Only <stdint.h> and <stddef.h> (freestanding headers) are used anywhere. */
#ifndef LIBC_MIN_H
#define LIBC_MIN_H

#include <stddef.h>
#include <stdint.h>

void     *memcpy(void *dst, const void *src, size_t n);
void     *memmove(void *dst, const void *src, size_t n);
void     *memset(void *dst, int c, size_t n);
int       memcmp(const void *a, const void *b, size_t n);
size_t    strlen(const char *s);
size_t    strnlen(const char *s, size_t max);
char     *strcpy(char *dst, const char *src);
char     *strncpy(char *dst, const char *src, size_t n);
char     *strcat(char *dst, const char *src);
int       strcmp(const char *a, const char *b);
int       strncmp(const char *a, const char *b, size_t n);

/* snprintf: %s %c %d %i %u %x %X %p %% with optional '0' flag and width.
 * Returns the number of characters that would have been written (C99), and
 * always NUL-terminates when size > 0. Floats are deliberately unsupported. */
int       snprintf(char *buf, size_t size, const char *fmt, ...)
          __attribute__((format(printf, 3, 4)));
int       vsnprintf(char *buf, size_t size, const char *fmt, __builtin_va_list ap);

/* IEEE 802.3 CRC-32 (poly 0xEDB88320, reflected). Used by the flash database,
 * the USB DB.BIN container and OTA image validation. */
/* Standard IEEE 802.3 / zlib CRC32 (init 0xFFFFFFFF, reflected, final xor).
 * Use this for the user database and for anything a desktop tool must reproduce. */
uint32_t  crc32_ieee(const void *data, size_t len, uint32_t seed);
uint32_t  crc32_update(uint32_t crc, const void *data, size_t len);

/* MPEG-2 PSI/SI CRC32: poly 0x04C11DB7, MSB-first, init 0xFFFFFFFF, no final
 * xor. A section that carries its own correct CRC returns 0. This is a DIFFERENT
 * algorithm from the one above; mixing them up silently rejects good sections. */
uint32_t  crc32_mpeg2(const void *data, size_t len);

uint32_t  bcd_to_bin(uint8_t bcd);
uint8_t   bin_to_bcd(uint32_t v);

#endif /* LIBC_MIN_H */
