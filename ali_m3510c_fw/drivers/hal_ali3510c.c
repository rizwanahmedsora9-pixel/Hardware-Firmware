#include "drivers/hal_ali3510c.h"
#include "os/osal.h"
#include "os/libc_min.h"

#if !defined(__mips__)
/* Host fixtures: the register array is plain storage, so a peripheral whose
 * reads have side effects registers a byte-access hook here (see the header). */
static uint32_t          s_trap_base, s_trap_len;
static hal_host_read_fn  s_trap_rd;
static hal_host_write_fn s_trap_wr;

void hal_host_register_trap(uint32_t base, uint32_t len,
                            hal_host_read_fn rd, hal_host_write_fn wr)
{
    s_trap_base = base; s_trap_len = len; s_trap_rd = rd; s_trap_wr = wr;
}

uint8_t hal_host_byte_read(uint32_t addr);
uint8_t hal_host_byte_read(uint32_t addr)
{
    if (s_trap_rd && addr - s_trap_base < s_trap_len) return s_trap_rd(addr);
    return *((volatile uint8_t *)g_host_regs + HOST_BYTE_OFF(addr));
}

void hal_host_byte_write(uint32_t addr, uint8_t v);
void hal_host_byte_write(uint32_t addr, uint8_t v)
{
    if (s_trap_wr && addr - s_trap_base < s_trap_len) { s_trap_wr(addr, v); return; }
    *((volatile uint8_t *)g_host_regs + HOST_BYTE_OFF(addr)) = v;
}
#endif

/* The 24KEc counter runs at half the core clock. */
#define COUNT_HZ        (BOARD_CPU_MHZ * 1000000u / 2u)
#define COUNT_PER_MS    (COUNT_HZ / 1000u)

static uint32_t s_last_count;
static uint32_t s_millis;
static uint32_t s_frac;          /* counts carried over from the last interval */
static int      s_console_ok = 1;

static inline uint32_t cp0_count(void)
{
#if defined(__mips__)
    uint32_t v;
    __asm__ volatile("mfc0 %0, $9" : "=r"(v));
    return v;
#else
    return 0;                       /* host build: timebase frozen (syntax checks only) */
#endif
}

static inline uint32_t cp0_status(void)
{
#if defined(__mips__)
    uint32_t v;
    __asm__ volatile("mfc0 %0, $12" : "=r"(v));
    return v;
#else
    return 0;
#endif
}

static inline void cp0_status_set(uint32_t v)
{
#if defined(__mips__)
    __asm__ volatile("mtc0 %0, $12" :: "r"(v));
#endif
    (void)v;
}

void hal_early_init(void)
{
    s_last_count = cp0_count();
    s_millis = 0;
    s_frac = 0;
    hal_wdt_disable();
}

void hal_clock_init(void)
{
    /* The vendor bootloader has already programmed PLLs and DRAM before it jumps
     * to us; re-programming them from here is how boards get bricked. We only
     * read back the straps so the log tells the truth about the part in use. */
    hal_soc_report();
}

void hal_console_init(uint32_t baud)
{
    (void)baud;   /* The loader leaves the UART at 115200 8E1; do not touch it. */
    s_console_ok = 1;
}

void hal_putc(char c)
{
#if defined(__linux__)
    /* Hosted build: the console is stdout, so `make check` shows real output. */
    osal_host_putc(c);
    (void)s_console_ok;
    return;
#else
    if (!s_console_ok) return;
    /* Bounded wait: a wrong UART mapping must not hang the boot. */
    for (uint32_t spin = 0; spin < 200000u; spin++) {
        if (REG8(UART0_STAT) & UART0_TX_READY) {
            REG8(UART0_DATA) = (uint8_t)c;
            return;
        }
    }
    s_console_ok = 0;   /* give up once, then stay quiet instead of spinning forever */
#endif
}

void hal_puts(const char *s) { while (*s) hal_putc(*s++); }

void hal_printf(const char *fmt, ...)
{
    char buf[192];
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    __builtin_va_end(ap);
    hal_puts(buf);
}

int hal_getc(void)
{
    if (!(REG8(UART0_STAT) & UART0_RX_READY)) return -1;
    return (int)REG8(UART0_DATA);
}

uint32_t hal_millis(void)
{
    uint32_t now = cp0_count();
    uint32_t delta = now - s_last_count;
    s_last_count = now;

    /* Whole seconds first: after a long gap (an interrupt-free flash erase, a
     * spin in a driver) the phase of the sub-millisecond remainder is meaningless. */
    if (delta >= COUNT_PER_MS) {
        uint32_t ms = delta / COUNT_PER_MS;
        s_millis += ms;
        delta -= ms * COUNT_PER_MS;
        s_frac = 0;
    }

    /* Then keep the remainder. Truncating each interval to whole milliseconds was
     * a real boot hang: hal_delay_ms() polls this function every few dozen counts,
     * every poll produced 0 ms, and the timeout never expired. Found by running
     * the image in sim/ — it stopped inside the first hal_delay_ms(10) at
     * tuner_init(). s_frac < COUNT_PER_MS and delta < COUNT_PER_MS here, so the
     * sum fits and cannot wrap; no 64-bit arithmetic on the delay path. */
    uint32_t acc = s_frac + delta;
    if (acc >= COUNT_PER_MS) {
        s_millis++;
        acc -= COUNT_PER_MS;
    }
    s_frac = acc;
    return s_millis;
}

void hal_delay_us(uint32_t us)
{
#if defined(__mips__)
    uint32_t start = cp0_count();
    uint32_t need = (uint32_t)(((uint64_t)us * COUNT_HZ) / 1000000ull);
    while ((uint32_t)(cp0_count() - start) < need) { }
#else
    (void)us;      /* host build: CP0 Count does not tick, so there is nothing to wait on */
#endif
}

void hal_delay_ms(uint32_t ms)
{
#if defined(__mips__)
    uint32_t target = hal_millis() + ms;
    while ((int32_t)(hal_millis() - target) < 0) { }
#else
    (void)ms;
#endif
}

void hal_wdt_disable(void)
{
    /* Two writes, the pair the vendor loader uses before it hands over. */
    REG32(WDT_CTRL) = 0;
    REG32(WDT_TRIGGER) = 0;
}

void hal_reboot(void)
{
    /* Verified sequence: arm reset magic, then key. Never returns. */
    REG32(WDT_CTRL) = WDT_MAGIC_RESET;
    REG32(WDT_TRIGGER) = WDT_TRIGGER_KEY;
    for (;;) { }
}

void hal_panic(const char *why)
{
    hal_printf("\n*** PANIC: %s ***\n", why ? why : "(no reason)");
    for (;;) { }
}

void hal_soc_report(void)
{
    uint32_t straps = hal_soc_straps();
    hal_printf("[soc] chip id 0x%04X rev %u  straps 0x%08X  cpu %u MHz\n",
               hal_soc_chip_id(), hal_soc_rev_id(), straps, BOARD_CPU_MHZ);
}

uint32_t hal_irq_save(void)
{
    uint32_t old = cp0_status();
    cp0_status_set(old & ~0x1u);      /* clear IE */
    return old;
}

void hal_irq_restore(uint32_t state) { cp0_status_set(state); }
