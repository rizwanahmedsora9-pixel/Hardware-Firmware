/* Cooperative (non-preemptive) task scheduler and OS abstraction layer.
 *
 * There is no RTOS by design: every task runs to completion and returns. Tasks
 * that touch the tuner or flash hold the "bus" for microseconds, so a simple
 * round-robin scheduler is sufficient and keeps the image small. */
#ifndef OSAL_H
#define OSAL_H

#include <stdint.h>
#include <stddef.h>
#include "os/libc_min.h"

#define OSAL_MAX_TASKS      12
#define OSAL_TASK_FOREVER   0u

typedef struct {
    const char *name;
    void      (*fn)(void);
    uint32_t    period_ms;      /* 0 = run every pass */
    uint32_t    next_ms;
    uint8_t     active;
} osal_task_t;

void     osal_init(void);
int      osal_task_add(const char *name, void (*fn)(void), uint32_t period_ms);
void     osal_task_suspend(const char *name);
void     osal_task_resume(const char *name);
void     osal_run(void) __attribute__((noreturn));
void     osal_poll(void);                  /* one scheduler pass (used by tests) */
int      osal_task_count(void);            /* registered tasks, for the info screen */
uint32_t osal_uptime_ms(void);
void     osal_delay_ms(uint32_t ms);
void     osal_yield(void);
uint32_t osal_irq_save(void);
void     osal_irq_restore(uint32_t state);

#define OSAL_ASSERT(cond) do { \
    if (!(cond)) hal_panic("assertion failed: " #cond); \
} while (0)

/* Host-only verification hook: writes a 16-bit framebuffer as 8-bit PGM so the
 * OSD can be eyeballed on a PC. On the target this returns -1. */
int osal_write_file_pgm(const char *path, const uint16_t *px, int w, int h);

/* Hosted console sink used by hal_putc when built with a desktop compiler. */
void osal_host_putc(char c);

#endif /* OSAL_H */
