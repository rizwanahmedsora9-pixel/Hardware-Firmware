/* Compiler-runtime 64-bit helpers (see os/int64_math.h).
 *
 * Every routine here is written against 32-bit halves on purpose: a 64-bit shift
 * by a variable count would compile to a call to __ashldi3, which is the function
 * being defined — the classic infinite recursion in hand-written runtime code.
 * Multiplication is avoided for the same reason (it may need __muldi3).
 *
 * Division is the restoring shift-subtract algorithm. The carry test keeps it
 * correct when the partial remainder would overflow 64 bits; without it, the
 * result is wrong for divisors above 2^63.
 */
#include "os/int64_math.h"

typedef union {
    uint64_t u;
    struct {
        uint32_t lo;
        uint32_t hi;
    } w;
} split64_t;

/* The whole target is little-endian by construction (MIPS -EL, and the SoC's
 * boot ROM is EL only), so "lo first" is a guarantee, not an assumption. */
/* C99-compatible static assertion (the tree is built with -std=c99). */
typedef char split64_size_check[(sizeof(split64_t) == 8) ? 1 : -1];

static unsigned bit64(uint64_t v, unsigned i)
{
    split64_t s;
    s.u = v;
    if (i < 32) return (s.w.lo >> i) & 1u;
    return (s.w.hi >> (i - 32u)) & 1u;
}

static uint64_t setbit64(uint64_t v, unsigned i)
{
    split64_t s;
    s.u = v;
    if (i < 32) s.w.lo |= (uint32_t)1u << i;
    else        s.w.hi |= (uint32_t)1u << (i - 32u);
    return s.u;
}

static uint64_t shl64(uint64_t v, unsigned c)
{
    split64_t s;
    s.u = v;
    if (c == 0) return v;
    if (c >= 64) return 0;
    if (c < 32) {
        s.w.hi = (s.w.hi << c) | (s.w.lo >> (32u - c));
        s.w.lo = s.w.lo << c;
    } else {
        s.w.hi = s.w.lo << (c - 32u);
        s.w.lo = 0;
    }
    return s.u;
}

static uint64_t shr64(uint64_t v, unsigned c)
{
    split64_t s;
    s.u = v;
    if (c == 0) return v;
    if (c >= 64) return 0;
    if (c < 32) {
        s.w.lo = (s.w.lo >> c) | (s.w.hi << (32u - c));
        s.w.hi = s.w.hi >> c;
    } else {
        s.w.lo = s.w.hi >> (c - 32u);
        s.w.hi = 0;
    }
    return s.u;
}

uint64_t __udivmoddi4(uint64_t n, uint64_t d, uint64_t *rem)
{
    if (d == 0) {                       /* no trap: a fault here would be a reboot */
        if (rem) *rem = 0;
        return 0;
    }
    if (n < d) {
        if (rem) *rem = n;
        return 0;
    }

    uint64_t q = 0, r = 0;
    for (int i = 63; i >= 0; i--) {
        unsigned carry = (unsigned)(r >> 63);
        r = shl64(r, 1u) | (uint64_t)bit64(n, (unsigned)i);
        q = shl64(q, 1u);
        if (carry || r >= d) {
            r -= d;
            q = setbit64(q, 0);
        }
    }
    if (rem) *rem = r;
    return q;
}

uint64_t __udivdi3(uint64_t n, uint64_t d) { return __udivmoddi4(n, d, 0); }
uint64_t __umoddi3(uint64_t n, uint64_t d)
{
    uint64_t r;
    (void)__udivmoddi4(n, d, &r);
    return r;
}

uint64_t __negdi2(uint64_t v)
{
    /* two's complement without a 64-bit negate helper */
    split64_t s;
    s.u = v;
    s.w.lo = ~s.w.lo;
    s.w.hi = ~s.w.hi;
    s.w.lo += 1u;
    if (s.w.lo == 0) s.w.hi += 1u;
    return s.u;
}

int64_t __divdi3(int64_t a, int64_t b)
{
    int neg = (a < 0) != (b < 0);
    uint64_t ua = (a < 0) ? __negdi2((uint64_t)a) : (uint64_t)a;
    uint64_t ub = (b < 0) ? __negdi2((uint64_t)b) : (uint64_t)b;
    uint64_t q = __udivdi3(ua, ub);
    return neg ? (int64_t)__negdi2(q) : (int64_t)q;
}

int64_t __moddi3(int64_t a, int64_t b)
{
    int neg = (a < 0);
    uint64_t ua = (a < 0) ? __negdi2((uint64_t)a) : (uint64_t)a;
    uint64_t ub = (b < 0) ? __negdi2((uint64_t)b) : (uint64_t)b;
    uint64_t r = __umoddi3(ua, ub);
    return neg ? (int64_t)__negdi2(r) : (int64_t)r;
}

uint64_t __ashldi3(uint64_t v, int c) { return (c <= 0) ? v : shl64(v, (unsigned)c); }
uint64_t __lshrdi3(uint64_t v, int c) { return (c <= 0) ? v : shr64(v, (unsigned)c); }

int64_t __ashrdi3(int64_t v, int c)
{
    if (c <= 0) return v;
    if (c >= 64) return (v < 0) ? -1 : 0;

    split64_t s;
    s.u = (uint64_t)v;
    unsigned n = (unsigned)c;
    uint32_t sign = (s.w.hi & 0x80000000u) ? 0xFFFFFFFFu : 0u;

    if (n < 32) {
        s.w.lo = (s.w.lo >> n) | (s.w.hi << (32u - n));
        s.w.hi = (s.w.hi >> n) | (sign << (32u - n));
    } else {
        /* n is 32..63 here; a shift by 32 is undefined for a 32-bit operand, so
         * the n == 32 case (no sign fill in the low word) is explicit. */
        uint32_t fill = (n == 32u) ? 0u : (sign << (64u - n));
        s.w.lo = (s.w.hi >> (n - 32u)) | fill;
        s.w.hi = sign;
    }
    return (int64_t)s.u;
}

int __ucmpdi2(uint64_t a, uint64_t b)
{
    if (a < b) return 0;
    if (a == b) return 1;
    return 2;
}

int __cmpdi2(int64_t a, int64_t b)
{
    if (a < b) return 0;
    if (a == b) return 1;
    return 2;
}
