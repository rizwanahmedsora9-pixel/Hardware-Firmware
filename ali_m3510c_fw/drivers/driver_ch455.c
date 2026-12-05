/* CH455 front-panel LED driver — see driver_ch455.h for protocol provenance. */
#include "drivers/driver_ch455.h"
#include "drivers/hal_ali3510c.h"
#include "os/libc_min.h"

/* --- board-level wiring configuration (verify on bench, docs/BRINGUP.md §2) -- */

/* Leftmost visible digit: most 4-digit STB panels wire DIG3 on the left down to
 * DIG0 on the right. Set to 0 if a bench "1234" reads "4321". */
#ifndef CH455_LEFTMOST_DIG
#define CH455_LEFTMOST_DIG      3
#endif

/* 1 = 7-segment mode (no decimal point; CH455 shifts G..A onto SEG7..SEG1 and
 * frees SEG0 for keyscan). 0 = 8-segment mode with decimal points. Default is
 * 8-segment so "Boot." / clock colons / decimal points work. */
#ifndef CH455_USE_7SEG_MODE
#define CH455_USE_7SEG_MODE     0
#endif

/* 0 = MMIO mailbox at 0xB8070004 (project spec address).
 * 1 = open-drain GPIO bit-bang (fallback if bench capture shows plain GPIOs). */
#ifndef CH455_TRANSPORT_GPIO
#define CH455_TRANSPORT_GPIO    0
#endif

/* Optional MMIO strobe/busy bits: left 0 until measured so an unverified bit
 * can never wedge boot in a polling loop. */
#ifndef CH455_MMIO_GO_BIT
#define CH455_MMIO_GO_BIT       0u
#endif
#ifndef CH455_MMIO_BUSY_MASK
#define CH455_MMIO_BUSY_MASK    0u
#endif

#define CH455_INTER_CMD_US      80u     /* conservative gap between frames     */
#define CH455_TIMEOUT_LOOPS     50000u

#if CH455_TRANSPORT_GPIO
/* GPIO bit-bang pins (UNVERIFIED defaults: SoC GPIO data/dir block at +0x2E000). */
#ifndef CH455_GPIO_SCL_BIT
#define CH455_GPIO_SCL_BIT      4u
#endif
#ifndef CH455_GPIO_SDA_BIT
#define CH455_GPIO_SDA_BIT      5u
#endif
#define CH455_GPIO_BLOCK        (ALI_SOC_BASE + 0x2E000UL)
#define CH455_GPIO_DIR          (CH455_GPIO_BLOCK + 0x00UL)
#define CH455_GPIO_DATA         (CH455_GPIO_BLOCK + 0x04UL)
#define CH455_BIT_DELAY_US      4u      /* <= 125 kHz SCL, inside CH455 timing */
#endif

/* --- driver state ---------------------------------------------------------- */

static uint8_t  s_segs[4];              /* raw segment byte per visible column 0..3 */
static uint8_t  s_valid[4];             /* 0 = hardware digit not yet written       */
static char     s_text[5];              /* last requested 4-character text          */
static uint8_t  s_sys = CH455_SYS_ENA;
static int      s_sys_valid;
static int      s_brightness = 8;       /* 1..8, 8 = max (INTENS field = 0)         */
static uint32_t s_writes;

/* --- segment font ---------------------------------------------------------- */

uint8_t ch455_char_to_segments(char c)
{
    switch (c) {
    case '0': return 0x3Fu;
    case '1': return 0x06u;
    case '2': return 0x5Bu;
    case '3': return 0x4Fu;
    case '4': return 0x66u;
    case '5': case 's': case 'S': return 0x6Du;
    case '6': return 0x7Du;
    case '7': return 0x07u;
    case '8': return 0x7Fu;
    case '9': return 0x6Fu;
    case 'A': case 'a': return 0x77u;
    case 'B': case 'b': return 0x7Cu;
    case 'C': return 0x39u;
    case 'c': return 0x58u;
    case 'D': case 'd': return 0x5Eu;
    case 'E': case 'e': return 0x79u;
    case 'F': case 'f': return 0x71u;
    case 'G': case 'g': return 0x3Du;
    case 'H': return 0x76u;
    case 'h': return 0x74u;
    case 'I': return 0x06u;
    case 'i': return 0x04u;
    case 'J': case 'j': return 0x1Eu;
    case 'L': case 'l': return 0x38u;
    case 'M': case 'm': return 0x37u;   /* A+B+C+E+F: twin uprights + top bar */
    case 'N': return 0x36u;
    case 'n': return 0x54u;
    case 'O': return 0x3Fu;
    case 'o': return 0x5Cu;
    case 'P': case 'p': return 0x73u;
    case 'q': return 0x67u;
    case 'R': case 'r': return 0x50u;
    case 'T': case 't': return 0x78u;
    case 'U': return 0x3Eu;
    case 'u': return 0x1Cu;
    case 'Y': case 'y': return 0x6Eu;
    case '-': return 0x40u;
    case '_': return 0x08u;
    case '=': return 0x48u;
    case '"': return 0x22u;
    case '\'': return 0x02u;
    case ' ': default:  return 0x00u;
    }
}

/* --- transport ------------------------------------------------------------- */

#if CH455_TRANSPORT_GPIO

static void gpio_scl(int high)
{
    /* Open-drain: driving "high" means switching the pin back to input so the
     * external pull-up raises it; driving "low" drives a 0 as an output. */
    if (high) REG32(CH455_GPIO_DIR) &= ~(1u << CH455_GPIO_SCL_BIT);
    else { REG32(CH455_GPIO_DATA) &= ~(1u << CH455_GPIO_SCL_BIT);
           REG32(CH455_GPIO_DIR) |= (1u << CH455_GPIO_SCL_BIT); }
    hal_delay_us(CH455_BIT_DELAY_US);
}

static void gpio_sda(int high)
{
    if (high) REG32(CH455_GPIO_DIR) &= ~(1u << CH455_GPIO_SDA_BIT);
    else { REG32(CH455_GPIO_DATA) &= ~(1u << CH455_GPIO_SDA_BIT);
           REG32(CH455_GPIO_DIR) |= (1u << CH455_GPIO_SDA_BIT); }
    hal_delay_us(CH455_BIT_DELAY_US);
}

static void bus_start(void)
{
    gpio_sda(1); gpio_scl(1);
    gpio_sda(0);                 /* SDA falling while SCL high = START */
    gpio_scl(0);
}

static void bus_stop(void)
{
    gpio_sda(0); gpio_scl(1);
    gpio_sda(1);                 /* SDA rising while SCL high = STOP */
}

static void bus_out_byte(uint8_t b)
{
    for (int i = 7; i >= 0; i--) {
        gpio_sda((b >> i) & 1u);
        gpio_scl(1);
        gpio_scl(0);
    }
}

static int bus_xfer(uint8_t cmd, uint8_t data, int read_data, uint8_t *in)
{
    bus_start();
    bus_out_byte(cmd);
    gpio_sda(1); gpio_scl(1); gpio_scl(0);       /* ACK1 = 1 */
    if (!read_data) {
        bus_out_byte(data);
    } else {
        uint8_t v = 0;
        gpio_sda(1);
        for (int i = 7; i >= 0; i--) {
            gpio_scl(1);
            if (REG32(CH455_GPIO_DATA) & (1u << CH455_GPIO_SDA_BIT)) v |= (uint8_t)(1u << i);
            gpio_scl(0);
        }
        if (in) *in = v;
    }
    gpio_sda(1); gpio_scl(1); gpio_scl(0);       /* ACK2 = 1 */
    bus_stop();
    s_writes++;
    return 0;
}

#else /* MMIO mailbox transport */

static int bus_xfer(uint8_t cmd, uint8_t data, int read_data, uint8_t *in)
{
    uint32_t word = ((uint32_t)cmd << 8) | (uint32_t)data | CH455_MMIO_GO_BIT;
    if (read_data) word |= (1u << 31);           /* read strobe, MMIO contract */
    REG32(CH455_MMIO_DATA) = word;
    s_writes++;

#if CH455_MMIO_BUSY_MASK != 0
    for (uint32_t spin = 0; spin < CH455_TIMEOUT_LOOPS; spin++) {
        if (!(REG32(CH455_MMIO_STAT) & CH455_MMIO_BUSY_MASK)) {
            if (read_data && in) *in = (uint8_t)(REG32(CH455_MMIO_DATA) & 0xFFu);
            hal_delay_us(CH455_INTER_CMD_US);
            return 0;
        }
    }
    return -1;
#else
    if (read_data && in) *in = (uint8_t)(REG32(CH455_MMIO_DATA) & 0xFFu);
    hal_delay_us(CH455_INTER_CMD_US);
    return 0;
#endif
}

#endif /* CH455_TRANSPORT_GPIO */

static void flush_sys(void)
{
    uint8_t intens_field = (uint8_t)((8 - s_brightness) & 7);   /* 0 = max brightness */
    uint8_t v = (uint8_t)((s_sys & (CH455_SYS_ENA | CH455_SYS_SLEEP | CH455_SYS_7SEG)) |
                          ((uint8_t)intens_field << 4));
    if (bus_xfer(CH455_CMD_SYS, v, 0, 0) == 0) s_sys_valid = 1;
}

static uint8_t wire_segments(uint8_t seg8)
{
#if CH455_USE_7SEG_MODE
    /* CH455DS1 §8.4: in 7-segment mode SEG7..SEG1 carry G..A, so drop DP and
     * shift the 7 segment bits left by one. */
    return (uint8_t)((seg8 & 0x7Fu) << 1);
#else
    return seg8;
#endif
}

static int digit_cmd_for_column(int col)
{
    int dig = (CH455_LEFTMOST_DIG == 3) ? (3 - col) : col;
    return CH455_CMD_DIG0 + 2 * dig;
}

/* --- public API ------------------------------------------------------------ */

int ch455_init(void)
{
    memset(s_segs, 0, sizeof s_segs);
    memset(s_valid, 0, sizeof s_valid);
    memcpy(s_text, "    ", 5);
    s_brightness = 8;
    s_sys = CH455_SYS_ENA | (CH455_USE_7SEG_MODE ? CH455_SYS_7SEG : 0u);
    s_sys_valid = 0;
    flush_sys();
    ch455_show_text("    ");
    return 0;
}

int ch455_probe(void)
{
    /* CH455 has no device-ID register (CH455DS1 §6); initialising system params
     * within the bus timeout is the only non-destructive probe available. */
    flush_sys();
    return s_sys_valid ? 0 : -1;
}

void ch455_show_text(const char *text)
{
    uint8_t next[4] = { 0, 0, 0, 0 };
    char canon[5] = { ' ', ' ', ' ', ' ', '\0' };
    int col = 0;

    if (!text) text = "";
    for (const char *p = text; *p && col < 4; p++) {
        if (*p == '.' && col > 0) {
#if !CH455_USE_7SEG_MODE
            next[col - 1] |= CH455_SEG_DP;
#endif
            continue;
        }
        if (*p == '.') continue;
        next[col] = ch455_char_to_segments(*p);
        canon[col] = *p;
        col++;
    }

    if (!s_sys_valid) flush_sys();
    for (int c = 0; c < 4; c++) {
        if (!s_valid[c] || s_segs[c] != next[c]) {
            if (bus_xfer((uint8_t)digit_cmd_for_column(c), wire_segments(next[c]), 0, 0) == 0) {
                s_segs[c] = next[c];
                s_valid[c] = 1;
            }
        }
    }
    memcpy(s_text, canon, sizeof s_text);
}

void ch455_show_channel(int ch_num)
{
    if (ch_num <= 0 || ch_num > 9999) {
        ch455_show_text("----");
        return;
    }
    char buf[8];
    snprintf(buf, sizeof buf, "%4d", ch_num);
    ch455_show_text(buf);
}

int ch455_set_brightness(int level)
{
    if (level < 1 || level > 8) return -1;
    if (level == s_brightness && s_sys_valid) return 0;
    s_brightness = level;
    flush_sys();
    return 0;
}

void ch455_sleep(int on)
{
    if (on) s_sys |= CH455_SYS_SLEEP;
    else    s_sys = (uint8_t)((s_sys & ~CH455_SYS_SLEEP) | CH455_SYS_ENA);
    s_sys_valid = 0;
    flush_sys();
}

int ch455_read_key(void)
{
    uint8_t v = 0xFFu;
    if (bus_xfer(CH455_CMD_READ_KEY, 0, 1, &v) != 0) return -1;
    /* CH455DS1 §6.3: bit7=0, bit6=1 while pressed (0 on release), bit2=1,
     * bits5:3 = row scan code, bits1:0 = column scan code (0x44..0x7F pressed). */
    if (v == 0xFFu || !(v & 0x40u)) return -1;
    return (int)(v & 0x3Fu);
}

int ch455_has_ack(void)
{
#if CH455_TRANSPORT_GPIO
    return 1;   /* GPIO fallback samples SDA during ACK slots (bus_out_ack) */
#else
    return 0;   /* write-only MMIO mailbox cannot observe the CH455 ACK bit */
#endif
}

const char *ch455_last_text(void) { return s_text; }
uint32_t    ch455_bus_writes(void) { return s_writes; }
