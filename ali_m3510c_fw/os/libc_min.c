#include "os/libc_min.h"

void *memcpy(void *dst, const void *src, size_t n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    /* 4-byte fast path: DMA buffers and TS rings are word aligned. */
    while (n >= 4 && (((uintptr_t)d | (uintptr_t)s) & 3u) == 0) {
        *(uint32_t *)d = *(const uint32_t *)s;
        d += 4; s += 4; n -= 4;
    }
    while (n--) *d++ = *s++;
    return dst;
}

void *memmove(void *dst, const void *src, size_t n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    if (d == s || n == 0) return dst;
    if (d < s) return memcpy(dst, src, n);
    d += n; s += n;
    while (n--) *--d = *--s;
    return dst;
}

void *memset(void *dst, int c, size_t n)
{
    uint8_t *d = (uint8_t *)dst;
    uint8_t v = (uint8_t)c;
    while (n >= 4 && ((uintptr_t)d & 3u) == 0) {
        *(uint32_t *)d = (uint32_t)v | ((uint32_t)v << 8) | ((uint32_t)v << 16) | ((uint32_t)v << 24);
        d += 4; n -= 4;
    }
    while (n--) *d++ = v;
    return dst;
}

int memcmp(const void *a, const void *b, size_t n)
{
    const uint8_t *x = (const uint8_t *)a, *y = (const uint8_t *)b;
    for (size_t i = 0; i < n; i++)
        if (x[i] != y[i]) return (x[i] < y[i]) ? -1 : 1;
    return 0;
}

size_t strlen(const char *s) { const char *p = s; while (*p) p++; return (size_t)(p - s); }

size_t strnlen(const char *s, size_t max)
{
    size_t n = 0;
    while (n < max && s[n]) n++;
    return n;
}

char *strcpy(char *dst, const char *src) { char *d = dst; while ((*d++ = *src++) != '\0') {} return dst; }

char *strncpy(char *dst, const char *src, size_t n)
{
    size_t i = 0;
    for (; i < n && src[i]; i++) dst[i] = src[i];
    for (; i < n; i++) dst[i] = '\0';
    return dst;
}

char *strcat(char *dst, const char *src)
{
    char *d = dst + strlen(dst);
    while ((*d++ = *src++) != '\0') {}
    return dst;
}

int strcmp(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return (int)(uint8_t)*a - (int)(uint8_t)*b;
}

int strncmp(const char *a, const char *b, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        if (a[i] != b[i]) return (int)(uint8_t)a[i] - (int)(uint8_t)b[i];
        if (!a[i]) return 0;
    }
    return 0;
}

uint32_t crc32_update(uint32_t crc, const void *data, size_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    crc = ~crc;
    while (len--) {
        crc ^= *p++;
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(crc & 1u)));
    }
    return ~crc;
}

uint32_t crc32_ieee(const void *data, size_t len, uint32_t seed)
{
    return crc32_update(seed, data, len);
}

uint32_t crc32_mpeg2(const void *data, size_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    uint32_t crc = 0xFFFFFFFFu;
    while (len--) {
        crc ^= (uint32_t)(*p++) << 24;
        for (int k = 0; k < 8; k++)
            crc = (crc & 0x80000000u) ? ((crc << 1) ^ 0x04C11DB7u) : (crc << 1);
    }
    return crc;
}

uint32_t bcd_to_bin(uint8_t bcd) { return (uint32_t)((bcd >> 4) * 10u + (bcd & 0x0Fu)); }
uint8_t  bin_to_bcd(uint32_t v)  { return (uint8_t)(((v / 10u) % 10u) << 4 | (v % 10u)); }

/* ---------------------------------------------------------------- snprintf */

typedef struct { char *buf; size_t cap; size_t len; } out_t;

static void out_ch(out_t *o, char c)
{
    if (o->len + 1 < o->cap) o->buf[o->len] = c;
    o->len++;
}

static void out_pad(out_t *o, char c, int n)
{
    while (n-- > 0) out_ch(o, c);
}

static int utoa(char *tmp, uint32_t v, unsigned base, int upper)
{
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    int n = 0;
    do { tmp[n++] = digits[v % base]; v /= base; } while (v);
    return n;
}

int vsnprintf(char *buf, size_t size, const char *fmt, __builtin_va_list ap)
{
    out_t o = { buf, size, 0 };
    char tmp[34];

    for (; *fmt; fmt++) {
        if (*fmt != '%') { out_ch(&o, *fmt); continue; }
        fmt++;
        int zero = 0, left = 0, width = 0;
        /* Flags, in any order: zero padding and left justification. The left
         * flag was missing, so "[init] %-14s" printed the format text itself —
         * the first thing the simulator showed when it ran the image. */
        for (;;) {
            if (*fmt == '-') { left = 1; fmt++; }
            else if (*fmt == '0' && !left) { zero = 1; fmt++; }
            else break;
        }
        while (*fmt >= '0' && *fmt <= '9') { width = width * 10 + (*fmt - '0'); fmt++; }

        switch (*fmt) {
        case 's': {
            const char *s = __builtin_va_arg(ap, const char *);
            if (!s) s = "(null)";
            int n = (int)strnlen(s, 4096);
            if (!left) out_pad(&o, ' ', width - n);
            for (int i = 0; i < n; i++) out_ch(&o, s[i]);
            if (left) out_pad(&o, ' ', width - n);
            break;
        }
        case 'c': out_ch(&o, (char)__builtin_va_arg(ap, int)); break;
        case 'd': case 'i': {
            int32_t v = __builtin_va_arg(ap, int32_t);
            uint32_t u; int neg = 0;
            if (v < 0) { neg = 1; u = (uint32_t)(-(v + 1)) + 1u; } else u = (uint32_t)v;
            int n = utoa(tmp, u, 10, 0);
            int pad = width - n - neg;
            /* The sign goes outside the zero padding ("-042", never "0-42"). */
            if (left) {
                if (neg) out_ch(&o, '-');
            } else if (zero) {
                if (neg) out_ch(&o, '-');
                out_pad(&o, '0', pad);
            } else {
                out_pad(&o, ' ', pad);
                if (neg) out_ch(&o, '-');
            }
            while (n) out_ch(&o, tmp[--n]);
            if (left) out_pad(&o, ' ', pad);
            break;
        }
        case 'u': case 'x': case 'X': {
            uint32_t v = __builtin_va_arg(ap, uint32_t);
            unsigned base = (*fmt == 'u') ? 10u : 16u;
            int n = utoa(tmp, v, base, *fmt == 'X');
            int pad = width - n;
            if (!left) out_pad(&o, zero ? '0' : ' ', pad);
            while (n) out_ch(&o, tmp[--n]);
            if (left) out_pad(&o, ' ', pad);
            break;
        }
        case 'p': {
            uint32_t v = (uint32_t)(uintptr_t)__builtin_va_arg(ap, void *);
            out_ch(&o, '0'); out_ch(&o, 'x');
            int n = utoa(tmp, v, 16, 0);
            while (n < 8) { out_ch(&o, '0'); n++; }
            n = utoa(tmp, v, 16, 0);
            while (n) out_ch(&o, tmp[--n]);
            break;
        }
        case '%': out_ch(&o, '%'); break;
        case '\0': goto done;
        default: out_ch(&o, '%'); out_ch(&o, *fmt); break;
        }
    }
done:
    if (o.cap) {
        size_t end = (o.len < o.cap) ? o.len : o.cap - 1;
        o.buf[end] = '\0';
    }
    return (int)o.len;
}

int snprintf(char *buf, size_t size, const char *fmt, ...)
{
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    int r = vsnprintf(buf, size, fmt, ap);
    __builtin_va_end(ap);
    return r;
}
