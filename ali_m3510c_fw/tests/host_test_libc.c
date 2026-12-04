/* Hosted test for the minimal formatter.
 *
 * Why this exists: the simulator ran the real image and printed
 * "[init] %-14s display" — the firmware's own boot log, mangled by its own
 * printf, because '-' (left justification) was not implemented. A formatter is
 * exactly the sort of code that is "obviously fine" until something reads the
 * output closely, so every flag combination the firmware uses is pinned here.
 */
#include "os/libc_min.h"
#include "drivers/hal_ali3510c.h"

#include <string.h>

static int g_fail;

/* CHECK_STR(expected, format, args...): the expected string first, because the
 * interesting part of the call is what came out, not what went in. */
#define CHECK_STR(want, fmt, ...)                                              \
    do {                                                                       \
        char buf[64];                                                          \
        int n = snprintf(buf, sizeof buf, fmt, ##__VA_ARGS__);                 \
        if (strcmp(buf, want) != 0) {                                          \
            hal_printf("FAIL %d: \"%s\" -> \"%s\", wanted \"%s\"\n",           \
                       __LINE__, fmt, buf, want);                              \
            g_fail++;                                                          \
        }                                                                      \
        if (n != (int)strlen(want)) {                                          \
            hal_printf("FAIL %d: \"%s\" returned %d, wanted %d\n",             \
                       __LINE__, fmt, n, (int)strlen(want));                   \
            g_fail++;                                                          \
        }                                                                      \
    } while (0)

/* Non-literal formats on purpose: gcc politely warns that "%-05d" is nonsense
 * (it is — '-' wins, which is exactly what is being pinned) and that a 10-byte
 * string cannot fit in 6 bytes (it cannot — that is the truncation contract).
 * Routing through a function keeps the test about our formatter, not gcc's. */
static int fmt_int(char *buf, size_t n, const char *fmt, int v)
{
    return snprintf(buf, n, fmt, v);
}

static int fmt_str(char *buf, size_t n, const char *fmt, const char *arg)
{
    return snprintf(buf, n, fmt, arg);
}

/* Called through a volatile pointer so gcc stops proving — correctly, for normal
 * code — that ten bytes do not fit in six, which would be an error rather than
 * the behaviour under test. */
static int (*volatile fmt_str_opaque)(char *, size_t, const char *, const char *) = fmt_str;

static void check_int(char *buf, const char *fmt, int v, const char *want, int line)
{
    (void)fmt_int(buf, 64, fmt, v);
    if (strcmp(buf, want) != 0) {
        hal_printf("FAIL %d: \"%s\" -> \"%s\", wanted \"%s\"\n", line, fmt, buf, want);
        g_fail++;
    }
}

int main(void)
{
    char buf[64];

    /* Plain conversions. */
    CHECK_STR("hello", "%s", "hello");
    CHECK_STR("-42", "%d", -42);
    CHECK_STR("0", "%d", 0);
    CHECK_STR("4000000000", "%u", 4000000000u);
    CHECK_STR("deadbeef", "%x", 0xdeadbeefu);
    CHECK_STR("DEADBEEF", "%X", 0xdeadbeefu);
    CHECK_STR("ok", "%c%c", 'o', 'k');
    CHECK_STR("100%", "100%%");
    CHECK_STR("0x81c00000", "%p", (void *)0x81c00000u);

    /* Width, zero padding, left justification. */
    CHECK_STR("   42", "%5d", 42);
    CHECK_STR("42   ", "%-5d", 42);
    CHECK_STR("42   |", "%-5d|", 42);
    CHECK_STR("00042", "%05d", 42);
    check_int(buf, "%-05d", 42, "42   ", __LINE__);          /* '-' wins over '0' */
    CHECK_STR("  ff", "%4x", 0xff);
    CHECK_STR("ff  |", "%-4x|", 0xff);
    CHECK_STR("00deadbe", "%08x", 0xdeadbeu);

    /* The line the simulator caught. */
    CHECK_STR("[init] display        ok", "[init] %-14s %s", "display", "ok");
    CHECK_STR("[init] sat2ip         ok", "[init] %-14s %s", "sat2ip", "ok");
    CHECK_STR("ab |", "%-3s|", "ab");

    /* Narrow fields must not truncate, and negative zero padding keeps the sign
     * in front of the zeros. */
    CHECK_STR("abc", "%1s", "abc");
    CHECK_STR("abc", "%2s", "abc");
    CHECK_STR("abc", "%-2s", "abc");
    CHECK_STR("-042", "%04d", -42);

    /* Truncation contract: always NUL-terminated, always returns the full length. */
    {
        char small[6];
        int n = fmt_str_opaque(small, sizeof small, "%s", "0123456789");
        if (strcmp(small, "01234") != 0 || n != 10) {
            hal_printf("FAIL: truncation -> \"%s\" (%d)\n", small, n);
            g_fail++;
        }
    }

    hal_printf("PASS: %d failure(s)\n", g_fail);
    return g_fail ? 1 : 0;
}
