/* ALi M3510C SoC support: register access, clocks, 1 ms timebase, UART console,
 * watchdog and reset.
 *
 * REGISTER TRUTH LEVEL
 * --------------------
 * ALI_SOC_BASE = 0xB8000000, the chip-ID register at +0x00 and the UART at
 * 0xB8018300 come from the vendor MIPS SDK (ALI_SOC_BASE / readl(ALI_SOC_BASE)>>16)
 * and from published ALi M3801 work — they are verified against silicon by others
 * and against this project's own bootloader disassembly.
 * Everything marked UNVERIFIED is a placeholder for a block whose register
 * semantics are not public: it compiles, it is timeout-guarded, and it must be
 * validated on a bench before anyone trusts it. See docs/BRINGUP.md.
 */
#ifndef HAL_ALI3510C_H
#define HAL_ALI3510C_H

#include <stdint.h>
#include <stddef.h>

#define ALI_SOC_BASE        0xB8000000UL

/* On the target these are the real wide loads/stores. On a hosted build the same
 * names resolve to a 1 MiB mock window covering 0xB8000000..0xB80FFFFF so drivers
 * can be unit-tested on a PC without dereferencing a physical address that does
 * not exist — and without distinct peripheral blocks aliasing onto each other
 * (an earlier 4 KiB mask folded 0xB8070004 and 0xB8080004 onto the same word).
 * The mock is a test fixture, never a substitute for a bench run. */
#if defined(__mips__)
#define REG32(a)            (*(volatile uint32_t *)(uintptr_t)(a))
#define REG16(a)            (*(volatile uint16_t *)(uintptr_t)(a))
#define REG8(a)             (*(volatile uint8_t  *)(uintptr_t)(a))
#else
#define HOST_REG_WORDS      0x40000u    /* 1 MiB / 4: exact index for B800_0000..B80F_FFFC */
extern volatile uint32_t g_host_regs[HOST_REG_WORDS];
#define HOST_REG_IDX(a)     ((((uintptr_t)(a) - (uintptr_t)ALI_SOC_BASE) >> 2) & (HOST_REG_WORDS - 1u))
#define HOST_BYTE_OFF(a)    (((uintptr_t)(a) - (uintptr_t)ALI_SOC_BASE) & (HOST_REG_WORDS * 4u - 1u))
#define REG32(a)            (g_host_regs[HOST_REG_IDX(a)])
#define REG16(a)            (*(volatile uint16_t *)((volatile uint8_t *)g_host_regs + (HOST_BYTE_OFF(a) & ~(uintptr_t)1u)))
#define REG8(a)             (*((volatile uint8_t *)g_host_regs + HOST_BYTE_OFF(a)))

/* Test seam: a fixture that needs read-to-pop / write-1-to-clear semantics
 * (the IR controller's FIFO) installs handlers with hal_host_register_trap().
 * Target builds have no such hook -- the real peripheral does this itself. */
typedef uint8_t (*hal_host_read_fn)(uint32_t addr);
typedef void    (*hal_host_write_fn)(uint32_t addr, uint8_t value);
void    hal_host_register_trap(uint32_t base, uint32_t len,
                               hal_host_read_fn rd, hal_host_write_fn wr);
uint8_t hal_host_byte_read(uint32_t addr);
void    hal_host_byte_write(uint32_t addr, uint8_t value);
#endif

/* Cached <-> uncached aliasing for the MIPS32 segments:
 *   KSEG0  0x80000000..0x9FFFFFFF  cached
 *   KSEG1  0xA0000000..0xBFFFFFFF  uncached (same 512 MiB physical bus window)
 * DMA engines take a *physical* bus address, not a CPU segment alias. */
#define KSEG0_TO_KSEG1(a)   ((uint32_t)(a) + 0x20000000UL)
#define KSEG1_TO_KSEG0(a)   ((uint32_t)(a) - 0x20000000UL)
#define PHYS_ADDR(p)        ((uint32_t)(uintptr_t)(p) & 0x1FFFFFFFUL)
#define DMA_ADDR(p)         PHYS_ADDR(p)

/* --- SoC identity (verified: this is exactly how the stock bootloader does it) */
#define SOC_ID_REG          (ALI_SOC_BASE + 0x00UL)
#define SOC_STRAP_REG       (ALI_SOC_BASE + 0x70UL)

static inline uint16_t hal_soc_chip_id(void) { return (uint16_t)(REG32(SOC_ID_REG) >> 16); }
static inline uint8_t  hal_soc_rev_id(void)  { return (uint8_t)(REG32(SOC_ID_REG) & 0xFFu); }
static inline uint32_t hal_soc_straps(void)  { return REG32(SOC_STRAP_REG); }

/* --- Console UART: a 16550 at 0xB8018300 --------------------------------
 * THR/RBR at +0, IER +1, IIR/FCR +2, LCR +3, MCR +4, LSR +5, MSR +6, SCR +7.
 * The line-status register is a BYTE at +5 (bit5 THRE, bit6 TEMT, bit0 DR);
 * reading it as a word at +4 returns 0 for ever and, at +5, is an unaligned
 * word load that traps on this core. Cross-checked against AliSimulator's
 * 16550 model (docs/verification/VERIFICATION-ALISIMULATOR.md). */
#define UART0_BASE          0xB8018300UL
#define UART0_DATA          (UART0_BASE + 0x00UL)   /* THR (write) / RBR (read) */
#define UART0_STAT          (UART0_BASE + 0x05UL)   /* LSR: bit5 THRE, bit0 DR - byte access */
#define UART0_TX_READY      0x20u
#define UART0_RX_READY      0x01u

/* --- Reset/watchdog (verified sequence from the vendor chip.c) */
#define WDT_CTRL            (ALI_SOC_BASE + 0x18500UL)
#define WDT_MAGIC_RESET     0xFFFFF000UL
#define WDT_TRIGGER         (ALI_SOC_BASE + 0x18504UL)
#define WDT_TRIGGER_KEY     0x00000067UL

#define BOARD_CPU_MHZ       594u        /* strap 0x70[9:7]=0 -> 594 MHz (SDK table) */

void     hal_early_init(void);
void     hal_clock_init(void);
void     hal_console_init(uint32_t baud);
void     hal_putc(char c);
void     hal_puts(const char *s);
void     hal_printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
int      hal_getc(void);                 /* -1 when nothing is pending */
uint32_t hal_millis(void);
void     hal_delay_ms(uint32_t ms);
void     hal_delay_us(uint32_t us);
void     hal_wdt_disable(void);
void     hal_reboot(void) __attribute__((noreturn));
void     hal_panic(const char *why) __attribute__((noreturn));
void     hal_soc_report(void);           /* prints ID/rev/straps on the console */

uint32_t hal_irq_save(void);
void     hal_irq_restore(uint32_t state);

#endif /* HAL_ALI3510C_H */
