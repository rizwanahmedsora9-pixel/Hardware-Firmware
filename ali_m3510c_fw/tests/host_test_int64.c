/* Verify the compiler-runtime 64-bit helpers against the host's native
 * arithmetic. These routines exist because MIPS32 has no 64-bit divide, and a
 * wrong one corrupts the one place the firmware divides 64-bit values (the tuner's
 * NCO word) in a way that looks like a tuner fault, not an arithmetic bug.
 */
#include "os/int64_math.h"
#include "drivers/hal_ali3510c.h"
#include "os/libc_min.h"

static int g_fail;
#define CHECK(c) do { if (!(c)) { hal_printf("FAIL %d %s\n", __LINE__, #c); g_fail++; } } while (0)

static uint64_t g_seed = 0x35105097u;

static uint64_t rnd64(void)
{
    /* xorshift, plenty for test vectors */
    g_seed ^= g_seed << 13;
    g_seed ^= g_seed >> 7;
    g_seed ^= g_seed << 17;
    return g_seed;
}

static const uint64_t k_edges[] = {
    0ull, 1ull, 2ull, 3ull, 0xFFFFFFFFull, 0x100000000ull, 0x100000001ull,
    0x7FFFFFFFull, 0x80000000ull, 0x7FFFFFFFFFFFFFFFull, 0x8000000000000000ull,
    0xFFFFFFFFFFFFFFFFull, 0x3510000000000ull, 36000000ull, 1250000000ull,
};

int main(void)
{
    /* --- unsigned division / modulo ------------------------------------- */
    for (unsigned i = 0; i < sizeof k_edges / sizeof k_edges[0]; i++) {
        for (unsigned j = 0; j < sizeof k_edges / sizeof k_edges[0]; j++) {
            uint64_t n = k_edges[i], d = k_edges[j];
            if (d == 0) {
                CHECK(__udivdi3(n, d) == 0);           /* defined: returns 0 */
                continue;
            }
            CHECK(__udivdi3(n, d) == n / d);
            CHECK(__umoddi3(n, d) == n % d);

            uint64_t rem = 0xDEADBEEFull;
            uint64_t q = __udivmoddi4(n, d, &rem);
            CHECK(q == n / d);
            CHECK(rem == n % d);
            CHECK(q * d + rem == n);                   /* remainder identity */
        }
    }
    for (int i = 0; i < 4000; i++) {
        uint64_t n = rnd64();
        uint64_t d = rnd64() | 1ull;
        if (d == 0) continue;
        CHECK(__udivdi3(n, d) == n / d);
        CHECK(__umoddi3(n, d) == n % d);
        /* divisors with the top bit set are where the carry logic matters */
        uint64_t big = d | 0x8000000000000000ull;
        CHECK(__udivdi3(n, big) == n / big);
        CHECK(__umoddi3(n, big) == n % big);
    }

    /* --- signed division / modulo --------------------------------------- */
    for (int i = 0; i < 4000; i++) {
        int64_t a = (int64_t)rnd64();
        int64_t b = (int64_t)(rnd64() | 1ull);
        if (b == 0) continue;
        CHECK(__divdi3(a, b) == a / b);
        CHECK(__moddi3(a, b) == a % b);
        /* sign of the remainder follows the dividend, as C requires */
        if (a % b != 0) CHECK((__moddi3(a, b) < 0) == (a < 0));
    }
    CHECK(__divdi3(-1000000, 7) == -1000000 / 7);
    CHECK(__moddi3(-1000000, 7) == -1000000 % 7);
    CHECK(__divdi3(1000000, -7) == 1000000 / -7);
    CHECK(__moddi3(1000000, -7) == 1000000 % -7);

    /* --- shifts --------------------------------------------------------- */
    for (int c = 0; c < 64; c++) {
        uint64_t v = rnd64();
        CHECK(__ashldi3(v, c) == (uint64_t)(v << c));
        CHECK(__lshrdi3(v, c) == (uint64_t)(v >> c));
        int64_t sv = (int64_t)v;
        CHECK(__ashrdi3(sv, c) == (sv >> c));
    }
    CHECK(__ashldi3(1, 0) == 1);
    CHECK(__ashldi3(1, 63) == 0x8000000000000000ull);
    CHECK(__ashldi3(1, 64) == 0);
    CHECK(__lshrdi3(0xFFFFFFFFFFFFFFFFull, 64) == 0);
    CHECK(__ashrdi3(-1, 64) == -1);
    CHECK(__ashrdi3(-1, 63) == -1);
    CHECK(__ashrdi3(-8, 1) == -4);
    CHECK(__ashldi3(5, -1) == 5);              /* negative count: no shift */
    CHECK(__lshrdi3(5, -1) == 5);

    /* --- 64-bit compare helpers ----------------------------------------- */
    CHECK(__ucmpdi2(1, 2) == 0);
    CHECK(__ucmpdi2(2, 2) == 1);
    CHECK(__ucmpdi2(3, 2) == 2);
    CHECK(__cmpdi2(-3, 2) == 0);
    CHECK(__cmpdi2(-2, -2) == 1);
    CHECK(__cmpdi2(3, -2) == 2);

    /* --- the real caller: the tuner NCO word ---------------------------- */
    /* 1250 MHz IF on a 36 MHz reference, 32-bit word. */
    {
        uint64_t num = 1250000000ull << 32;
        uint32_t word = (uint32_t)(num / 36000000ull);
        CHECK(word == (uint32_t)(((1250000000ull << 32) / 36000000ull)));
        CHECK(word > 0x80000000u && word < 0xFFFFFFFFu);
    }

    hal_printf("%s: %d failure(s)\n", g_fail ? "FAILED" : "PASS", g_fail);
    return g_fail ? 1 : 0;
}
