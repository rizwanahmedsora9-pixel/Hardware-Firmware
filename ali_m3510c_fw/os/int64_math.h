/* 64-bit integer helpers for MIPS32 o32.
 *
 * MIPS32 has 32-bit registers and no 64-bit divide instruction, so the compiler
 * emits calls to the compiler-runtime routines below for division, modulo and
 * variable shifts of `long long`. A freestanding image linked with -nostdlib gets
 * no libgcc/compiler-rt, so the firmware must carry them.
 *
 * These are drop-in definitions of the standard helper names (__udivdi3 and
 * friends). Only what this firmware actually uses is provided; add more here,
 * never in a driver, and add the case to tests/host_test_int64.c.
 */
#ifndef INT64_MATH_H
#define INT64_MATH_H

#include <stdint.h>

/* The compiler emits calls to these for 64-bit division/modulo and for variable
 * 64-bit shifts. Declaring them keeps the tree honest: a caller that uses a
 * `long long` divide links, and tests can call them directly. */
uint64_t __udivdi3(uint64_t n, uint64_t d);
uint64_t __umoddi3(uint64_t n, uint64_t d);
uint64_t __udivmoddi4(uint64_t n, uint64_t d, uint64_t *rem);
uint64_t __negdi2(uint64_t v);
int64_t  __divdi3(int64_t a, int64_t b);
int64_t  __moddi3(int64_t a, int64_t b);
uint64_t __ashldi3(uint64_t v, int c);
uint64_t __lshrdi3(uint64_t v, int c);
int64_t  __ashrdi3(int64_t v, int c);
int      __ucmpdi2(uint64_t a, uint64_t b);
int      __cmpdi2(int64_t a, int64_t b);

#endif /* INT64_MATH_H */
