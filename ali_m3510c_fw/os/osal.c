#include "os/osal.h"
#include "drivers/hal_ali3510c.h"

static osal_task_t s_tasks[OSAL_MAX_TASKS];
static uint32_t    s_ticks;

void osal_init(void)
{
    memset(s_tasks, 0, sizeof s_tasks);
    s_ticks = 0;
}

int osal_task_add(const char *name, void (*fn)(void), uint32_t period_ms)
{
    if (!fn) return -1;
    for (int i = 0; i < OSAL_MAX_TASKS; i++) {
        if (s_tasks[i].fn) continue;
        s_tasks[i].name = name;
        s_tasks[i].fn = fn;
        s_tasks[i].period_ms = period_ms;
        s_tasks[i].next_ms = hal_millis();
        s_tasks[i].active = 1;
        return i;
    }
    return -1;
}

int osal_task_count(void)
{
    int n = 0;
    for (int i = 0; i < OSAL_MAX_TASKS; i++) if (s_tasks[i].fn) n++;
    return n;
}

static osal_task_t *find(const char *name)
{
    for (int i = 0; i < OSAL_MAX_TASKS; i++)
        if (s_tasks[i].fn && !strcmp(s_tasks[i].name, name)) return &s_tasks[i];
    return 0;
}

void osal_task_suspend(const char *name) { osal_task_t *t = find(name); if (t) t->active = 0; }
void osal_task_resume(const char *name)  { osal_task_t *t = find(name); if (t) t->active = 1; }

void osal_poll(void)
{
    uint32_t now = osal_uptime_ms();
    for (int i = 0; i < OSAL_MAX_TASKS; i++) {
        osal_task_t *t = &s_tasks[i];
        if (!t->fn || !t->active) continue;
        if ((int32_t)(now - t->next_ms) >= 0) {
            t->next_ms = now + t->period_ms;
            t->fn();
        }
    }
}

void osal_run(void)
{
    for (;;) {
        osal_poll();
        osal_yield();
    }
}

uint32_t osal_uptime_ms(void)
{
    s_ticks = hal_millis();
    return s_ticks;
}

void osal_delay_ms(uint32_t ms) { hal_delay_ms(ms); }

void osal_yield(void)
{
    /* WFI would be correct with interrupts enabled; without an ISR we simply
     * spin. The scheduler is polled, so this is a no-op by contract. */
}

uint32_t osal_irq_save(void)            { return hal_irq_save(); }
void     osal_irq_restore(uint32_t st)  { hal_irq_restore(st); }

#if !defined(__mips__)
/* Hosted builds: backing store for the REG32/REG16/REG8 mock in hal_ali3510c.h. */
volatile uint32_t g_host_regs[HOST_REG_WORDS];
#endif

#if defined(__linux__)
#include <stdio.h>
#endif

void osal_host_putc(char c)
{
#if defined(__linux__)
    fputc((int)(unsigned char)c, stdout);
    fflush(stdout);
#else
    (void)c;
#endif
}

int osal_write_file_pgm(const char *path, const uint16_t *px, int w, int h)
{
#if defined(__linux__)
    if (!path || !px || w <= 0 || h <= 0) return -1;
    FILE *f = fopen(path, "wb");
    if (!f) return -2;
    fprintf(f, "P5\n%d %d\n255\n", w, h);
    uint8_t line[720];
    for (int y = 0; y < h && y < 576; y++) {
        for (int x = 0; x < w && x < 720; x++) {
            uint16_t c = px[y * w + x];
            /* luminance from RGB555 plus alpha: transparent -> 0 (black) */
            unsigned r = (c >> 10) & 0x1F, g = (c >> 5) & 0x1F, b = c & 0x1F;
            unsigned lum = (r * 3u + g * 6u + b) / 10u * 255u / 31u;
            line[x] = (uint8_t)((c & 0x8000u) ? lum : 0u);
        }
        fwrite(line, 1, (size_t)w, f);
    }
    fclose(f);
    return 0;
#else
    (void)path; (void)px; (void)w; (void)h;
    return -1;
#endif
}
