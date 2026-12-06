/* Infrared remote input: SoC IR receiver (M6303 IRC) + NEC GPIO decoder.
 *
 * Primary path -- the M6303 IRC block at 0xB8018100 [verified against
 * AliSimulator's model, docs/verification/VERIFICATION-ALISIMULATOR.md]:
 *   0xB8018101  IR_REG_STATUS     RLC FIFO byte count (0 = empty)
 *   0xB8018108  IR_REG_SCANCODE   RLC data, read-to-pop
 *   0xB8018107  IR_REG_ACK        interrupt status, write-1-to-clear
 *   0xB8018106  IR_REG_IER        interrupt enable (bit0 RX, bit1 timeout)
 * The FIFO carries run-length-coded samples, NOT decoded scancodes: bit 7 is
 * the line level (1 = space, idle high) and bits 6..0 a count of 8 us ticks.
 * poll_rlc() rebuilds the NEC frame from those runs and feeds the same
 * ir_feed_edge() state machine the GPIO fallback uses.
 *
 * Verified scancodes (project specification):
 *   0x09 MENU    0x40 UP    0x19 DOWN    0x44 OK    0x45 EXIT / BACK
 *
 * All other scancode assignments in driver_ir.c are STARTING HYPOTHESES for the
 * ALi handset family, NOT measurements from this unit. Run ir_learn(1) and read
 * the 115200 8E1 console to capture the real table (docs/BRINGUP.md §4 step 7).
 *
 * Fallback path: software NEC edge-timing decoder on the GPIO pin at
 * 0xB802E004 bit 7 (UNVERIFIED pin). ir_feed_edge(level, us) is pure logic and
 * is unit-tested off-target with synthetic timings in tests/host_test_ir.c.
 */
#ifndef DRIVER_IR_H
#define DRIVER_IR_H

#include <stdint.h>
#include "drivers/hal_ali3510c.h"

#define IR_MMIO_BASE        0xB8018100UL
#define IR_REG_STATUS       (IR_MMIO_BASE + 0x01UL)   /* RLC FIFO byte count  */
#define IR_REG_IER          (IR_MMIO_BASE + 0x06UL)   /* interrupt enables    */
#define IR_REG_ACK          (IR_MMIO_BASE + 0x07UL)   /* status, write-1-clear */
#define IR_REG_SCANCODE     (IR_MMIO_BASE + 0x08UL)   /* RLC data, read-to-pop */
#define IR_STATUS_READY     (1u << 0)
#define IR_STATUS_ERROR     (1u << 1)                 /* +0x107 bit1: frame received, NOT an error */
#define IR_REG_CFG          (IR_MMIO_BASE + 0x00UL)   /* IRCCFG: bit7 run, bits1..0 /8 */
#define IR_CFG_ON           0x83u                     /* run, work clock /8 (8 us tick) */
#define IR_RLC_TICK_US      8u                        /* the IRC work clock    */
#define IR_RLC_LEVEL        0x80u                     /* bit 7 of an RLC byte  */

#define IR_GPIO_BASE        (ALI_SOC_BASE + 0x2E000UL)   /* UNVERIFIED */
#define IR_GPIO_DATA        (IR_GPIO_BASE + 0x04UL)
#define IR_GPIO_DIR         (IR_GPIO_BASE + 0x00UL)
#define IR_GPIO_BIT         7u
#define IR_ACTIVE_LOW       1

/* NEC timings in microseconds (nominal, 38 kHz carrier). */
#define NEC_LEAD_MARK       9000u
#define NEC_LEAD_SPACE      4500u
#define NEC_REPEAT_SPACE    2250u
#define NEC_BIT_MARK        560u
#define NEC_ZERO_SPACE      560u
#define NEC_ONE_SPACE       1690u
#define NEC_TOLERANCE_PCT   25u

/* Auto-repeat policy for held navigation keys on the MMIO path. Destructive or
 * toggling keys (OK, MENU, EXIT, POWER, MUTE) never auto-repeat. */
#define IR_REPEAT_DELAY_MS  380u
#define IR_REPEAT_RATE_MS   130u

typedef enum {
    KEY_NONE = 0,
    KEY_POWER = 0x0100, KEY_MENU, KEY_OK, KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT,
    KEY_EXIT, KEY_INFO, KEY_VOL_UP, KEY_VOL_DOWN, KEY_CH_UP, KEY_CH_DOWN,
    KEY_MUTE, KEY_EPG, KEY_FAV, KEY_SAT, KEY_AUDIO, KEY_LIST, KEY_TTX,
    KEY_RED, KEY_GREEN, KEY_YELLOW, KEY_BLUE,
    KEY_0, KEY_1, KEY_2, KEY_3, KEY_4, KEY_5, KEY_6, KEY_7, KEY_8, KEY_9,
    KEY_LAST
} ir_key_t;

typedef enum {
    IR_BACKEND_MMIO = 0,        /* default: M6303 RLC FIFO at 0xB8018100        */
    IR_BACKEND_NEC_GPIO = 1,    /* software NEC edge decoder on GPIO            */
    IR_BACKEND_BOTH = 2,        /* MMIO first, then NEC GPIO when idle          */
} ir_backend_t;

typedef struct {
    uint8_t  addr;
    uint8_t  cmd;               /* raw scancode (MMIO or NEC command byte) */
    uint16_t key;               /* ir_key_t, KEY_NONE if unmapped          */
    uint8_t  repeat;            /* 1 = auto-repeat of a held key           */
} ir_event_t;

int         ir_init(void);
void        ir_set_backend(ir_backend_t backend);
ir_backend_t ir_get_backend(void);
int         ir_poll(ir_event_t *ev);          /* 1 = event, 0 = none */
void        ir_flush(void);                   /* drop stale queued/latched keys */
uint16_t    ir_map_scancode(uint8_t scancode);/* pure key-table lookup */
int         ir_key_can_repeat(uint16_t key);

/* NEC edge decoder (also used by the host test suite). */
int      ir_feed_edge(int level, uint32_t duration_us);   /* 1 = frame complete */
uint16_t ir_take_key(void);                /* last decoded NEC key, then KEY_NONE */
void     ir_reset(void);
int      ir_learn(int on);                 /* log every scancode to the console */
const char *ir_key_name(uint16_t key);
uint32_t ir_frames_ok(void);
uint32_t ir_frames_bad(void);

#endif /* DRIVER_IR_H */
