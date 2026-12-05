/* CH455 front-panel 4-digit 7-segment LED (+ keyscan) driver.
 *
 * PART IDENTITY (correction to an earlier revision of this tree):
 *   WCH CH455 is a 4-digit common-cathode LED driver + 28-key scan controller
 *   with a 2-wire SCL/SDA interface. It is NOT a video encoder. Primary source:
 *   WCH "English DataSheet of CH455", Version 1C (CH455DS1.PDF), §5.4 and §6
 *   (http://wch.cn; mirror https://aitendo3.sakura.ne.jp/aitendo_data/product_img/ic/display/CH455/CH455DS1.PDF,
 *   read 2026-12-04).
 *
 * Datasheet-proven protocol (CH455DS1 v1C §6):
 *   - Write frame: START, byte1 (command, MSB first), ACK1(=1), byte2 (data),
 *     ACK2(=1), STOP. Neither acknowledge bit pulls SDA low.
 *   - 0x48 Set system parameter; byte2 = 0[INTENS:3][7SEG][SLEEP]0[ENA]:
 *       ENA    bit0     1 = display + keyscan enabled
 *       SLEEP  bit2     1 = low-power sleep
 *       7SEG   bit3     1 = 7-segment mode (SEG7..SEG1 = G..A, data << 1)
 *                       0 = 8-segment mode (SEG7..SEG0 = DP,G,F,E,D,C,B,A)
 *       INTENS bits6:4  000 = 8/8 brightness (max) ... 111 = 1/8 (min)
 *   - 0x68 / 0x6A / 0x6C / 0x6E: load raw segment data into DIG0..DIG3.
 *   - 0x4F: read key code (byte2 input).
 *
 * UNVERIFIED on silicon: how the ALi SoC exposes CH455 behind MMIO 0xB8070004
 * (project specification address). The transport is isolated in driver_ch455.c:
 * default is a 16-bit (cmd << 8) | data mailbox write with a bounded optional
 * busy poll; setting CH455_TRANSPORT_GPIO switches to open-drain SCL/SDA
 * bit-banging with the exact datasheet waveform, without touching any caller.
 * Digit order (DIG3..DIG0 vs DIG0..DIG3 left-to-right) is also board wiring:
 * verify with ch455_show_text("1234") on the bench.
 */
#ifndef DRIVER_CH455_H
#define DRIVER_CH455_H

#include <stdint.h>

#define CH455_MMIO_BASE         0xB8070000UL
#define CH455_MMIO_CTRL         (CH455_MMIO_BASE + 0x00UL)  /* UNVERIFIED */
#define CH455_MMIO_DATA         (CH455_MMIO_BASE + 0x04UL)  /* spec address */
#define CH455_MMIO_STAT         (CH455_MMIO_BASE + 0x08UL)  /* UNVERIFIED */

/* Datasheet command bytes (CH455DS1 v1C §6). */
#define CH455_CMD_SYS           0x48u
#define CH455_CMD_READ_KEY      0x4Fu
#define CH455_CMD_DIG0          0x68u
#define CH455_CMD_DIG1          0x6Au
#define CH455_CMD_DIG2          0x6Cu
#define CH455_CMD_DIG3          0x6Eu

#define CH455_SYS_ENA           0x01u
#define CH455_SYS_SLEEP         0x04u
#define CH455_SYS_7SEG          0x08u

/* Segment bit positions in 8-segment mode: bit0=A .. bit6=G, bit7=DP. */
#define CH455_SEG_A             0x01u
#define CH455_SEG_B             0x02u
#define CH455_SEG_C             0x04u
#define CH455_SEG_D             0x08u
#define CH455_SEG_E             0x10u
#define CH455_SEG_F             0x20u
#define CH455_SEG_G             0x40u
#define CH455_SEG_DP            0x80u

int         ch455_init(void);                 /* probe/enable display, blank digits */
int         ch455_probe(void);                /* alias kept for boot reporting     */
int         ch455_has_ack(void);              /* 1 GPIO ACK polled, 0 write-only MMIO */
void        ch455_show_text(const char *text);/* up to 4 chars, '.' attaches as DP */
void        ch455_show_channel(int ch_num);   /* 1..9999 right-aligned; <=0 "----" */
int         ch455_set_brightness(int level);  /* 1 (dimmest) .. 8 (brightest)      */
void        ch455_sleep(int on);
int         ch455_read_key(void);             /* 0..63 key code, or -1 none/error  */
uint8_t     ch455_char_to_segments(char c);   /* pure helper, unit-tested          */
const char *ch455_last_text(void);            /* cached 4-char string (NUL-term)   */
uint32_t    ch455_bus_writes(void);           /* diagnostic counter for tests      */

#endif /* DRIVER_CH455_H */
