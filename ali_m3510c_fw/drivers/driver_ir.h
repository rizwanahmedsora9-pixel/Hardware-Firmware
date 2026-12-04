/* NEC-protocol IR receiver: edge-timing decoder plus a key map.
 *
 * The decoder is pure logic — ir_feed_edge(level, microseconds) — so the whole
 * protocol is unit-testable on a PC with synthetic timings, which is what
 * tests/host_test_ir.c does. ir_poll() samples the GPIO in short 2 ms slices so
 * it never blocks the main loop for the length of a frame.
 *
 * TRUTH LEVEL: NEC is a published protocol and the decoder follows it. The GPIO
 * block address is the specification's, and the key table below is a *starting*
 * map for the F1F2 remote whose actual codes were never captured on this unit —
 * use ir_learn() to read the real ones off the handset. */
#ifndef DRIVER_IR_H
#define DRIVER_IR_H

#include <stdint.h>
#include "drivers/hal_ali3510c.h"

#define IR_GPIO_BASE        (ALI_SOC_BASE + 0x2E000UL)   /* UNVERIFIED, see BRINGUP §2 */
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

typedef enum {
    KEY_NONE = 0,
    KEY_POWER = 0x0100, KEY_MENU, KEY_OK, KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT,
    KEY_EXIT, KEY_INFO, KEY_VOL_UP, KEY_VOL_DOWN, KEY_CH_UP, KEY_CH_DOWN,
    KEY_MUTE, KEY_EPG, KEY_FAV, KEY_SAT, KEY_AUDIO, KEY_LIST, KEY_TTX,
    KEY_RED, KEY_GREEN, KEY_YELLOW, KEY_BLUE,
    KEY_0, KEY_1, KEY_2, KEY_3, KEY_4, KEY_5, KEY_6, KEY_7, KEY_8, KEY_9,
    KEY_LAST
} ir_key_t;

typedef struct {
    uint8_t  addr;
    uint8_t  cmd;
    uint16_t key;
    uint8_t  repeat;
} ir_event_t;

int      ir_init(void);
int      ir_poll(ir_event_t *ev);          /* 1 = event, 0 = none */
int      ir_feed_edge(int level, uint32_t duration_us);   /* 1 = key ready */
uint16_t ir_take_key(void);                /* last decoded key, then KEY_NONE */
void     ir_reset(void);
int      ir_learn(int on);                 /* print every decoded code to the console */
const char *ir_key_name(uint16_t key);
uint32_t ir_frames_ok(void);
uint32_t ir_frames_bad(void);

#endif /* DRIVER_IR_H */
