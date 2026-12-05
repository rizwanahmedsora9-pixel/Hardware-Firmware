/* Hosted test for IR input: NEC edge-timing decoder (synthetic timings) AND the
 * SoC hardware scancode FIFO at 0xB8080004 / 0xB8080008 (via the host reg mock).
 *
 * Covers: verified spec scancodes (MENU 0x09, UP 0x40, DOWN 0x19, OK 0x44,
 * EXIT 0x45), complement rejection, 10% timing jitter, repeat frames, MMIO
 * error flag, no auto-repeat on OK/MENU, and non-aliasing with CH455 0xB8070004. */
#include "drivers/driver_ir.h"
#include "drivers/driver_ch455.h"
#include "drivers/hal_ali3510c.h"
#include "os/libc_min.h"

static int g_fail;
#define CHECK(c) do { if (!(c)) { hal_printf("FAIL %d %s\n", __LINE__, #c); g_fail++; } } while (0)

/* level 0 = carrier on (button pressed), 1 = idle */
static int feed_frame(uint8_t addr, uint8_t cmd, int jitter_pct)
{
    uint32_t j = 100u + (uint32_t)jitter_pct;   /* percent, 100 = nominal */
    int done = 0;
    uint8_t bytes[4] = { addr, (uint8_t)~addr, cmd, (uint8_t)~cmd };

    ir_reset();
    done |= ir_feed_edge(0, NEC_LEAD_MARK);
    done |= ir_feed_edge(1, NEC_LEAD_SPACE);
    for (int b = 0; b < 4; b++) {
        for (int bit = 0; bit < 8; bit++) {
            uint32_t space = ((bytes[b] >> bit) & 1u) ? NEC_ONE_SPACE : NEC_ZERO_SPACE;
            done |= ir_feed_edge(0, NEC_BIT_MARK * j / 100u);
            done |= ir_feed_edge(1, space * j / 100u);
        }
    }
    done |= ir_feed_edge(0, NEC_BIT_MARK);        /* stop bit */
    done |= ir_feed_edge(1, 40000);               /* idle */
    return done;
}

static void test_spec_scancodes(void)
{
    CHECK(ir_map_scancode(0x09) == KEY_MENU);
    CHECK(ir_map_scancode(0x40) == KEY_UP);
    CHECK(ir_map_scancode(0x19) == KEY_DOWN);
    CHECK(ir_map_scancode(0x44) == KEY_OK);
    CHECK(ir_map_scancode(0x45) == KEY_EXIT);
    CHECK(ir_map_scancode(0xFF) == KEY_NONE);

    CHECK(ir_key_can_repeat(KEY_UP) == 1);
    CHECK(ir_key_can_repeat(KEY_DOWN) == 1);
    CHECK(ir_key_can_repeat(KEY_OK) == 0);
    CHECK(ir_key_can_repeat(KEY_MENU) == 0);
    CHECK(ir_key_can_repeat(KEY_EXIT) == 0);
}

static void test_mmio_fifo(void)
{
    ir_init();
    ir_set_backend(IR_BACKEND_MMIO);

    /* CH455 at 0xB8070004 and IR status at 0xB8080004 must be distinct words. */
    REG32(CH455_MMIO_DATA) = 0x1234u;
    REG32(IR_REG_STATUS) = 0;
    CHECK(REG32(CH455_MMIO_DATA) == 0x1234u);

    ir_event_t ev;
    memset(&ev, 0, sizeof ev);

    /* Press MENU (0x09): delivered once; holding it must NOT repeat. */
    REG32(IR_REG_SCANCODE) = 0x09u;
    REG32(IR_REG_STATUS) = IR_STATUS_READY;
    CHECK(ir_poll(&ev) == 1);
    CHECK(ev.cmd == 0x09u && ev.key == KEY_MENU && ev.repeat == 0);
    CHECK(ir_poll(&ev) == 0);                  /* latched MENU is suppressed */

    /* Release, then DOWN (0x19), release, then EXIT (0x45). */
    REG32(IR_REG_STATUS) = 0;
    CHECK(ir_poll(&ev) == 0);
    REG32(IR_REG_SCANCODE) = 0x19u;
    REG32(IR_REG_STATUS) = IR_STATUS_READY;
    CHECK(ir_poll(&ev) == 1 && ev.key == KEY_DOWN);

    REG32(IR_REG_STATUS) = 0;
    CHECK(ir_poll(&ev) == 0);
    REG32(IR_REG_SCANCODE) = 0x45u;
    REG32(IR_REG_STATUS) = IR_STATUS_READY;
    CHECK(ir_poll(&ev) == 1 && ev.key == KEY_EXIT);

    /* Error flag: counted as bad frame, never delivered as a key. */
    REG32(IR_REG_STATUS) = 0;
    (void)ir_poll(&ev);
    uint32_t bad0 = ir_frames_bad();
    REG32(IR_REG_SCANCODE) = 0x44u;
    REG32(IR_REG_STATUS) = IR_STATUS_READY | IR_STATUS_ERROR;
    CHECK(ir_poll(&ev) == 0);
    CHECK(ir_frames_bad() == bad0 + 1u);

    REG32(IR_REG_STATUS) = 0;
    REG32(CH455_MMIO_DATA) = 0;
}

int main(void)
{
    test_spec_scancodes();
    test_mmio_fifo();

    ir_init();
    ir_set_backend(IR_BACKEND_NEC_GPIO);

    /* 1. NEC frame: POWER (starting map 0x46) and verified MENU (0x09) */
    CHECK(feed_frame(0x00, 0x46, 0) == 1);
    CHECK(ir_take_key() == KEY_POWER);
    CHECK(ir_take_key() == KEY_NONE);
    CHECK(feed_frame(0x00, 0x09, 0) == 1);
    CHECK(ir_take_key() == KEY_MENU);

    /* 2. Volume up (starting map 0x42) and verified EXIT (0x45) */
    CHECK(feed_frame(0x00, 0x42, 0) == 1);
    CHECK(ir_take_key() == KEY_VOL_UP);
    CHECK(feed_frame(0x00, 0x45, 0) == 1);
    CHECK(ir_take_key() == KEY_EXIT);

    /* 3. 10 % jitter still decodes (real handsets are not precise) */
    CHECK(feed_frame(0x00, 0x44, 10) == 1);
    CHECK(ir_take_key() == KEY_OK);

    /* 4. broken complement = noise, must be rejected and must not produce a key */
    uint32_t bad_before = ir_frames_bad();
    {
        int done = 0;
        ir_reset();
        done |= ir_feed_edge(0, NEC_LEAD_MARK);
        done |= ir_feed_edge(1, NEC_LEAD_SPACE);
        for (int b = 0; b < 4; b++)
            for (int bit = 0; bit < 8; bit++) {
                done |= ir_feed_edge(0, NEC_BIT_MARK);
                done |= ir_feed_edge(1, NEC_ZERO_SPACE);
            }
        done |= ir_feed_edge(0, NEC_BIT_MARK);
        CHECK(done == 0);
    }
    CHECK(ir_frames_bad() > bad_before);
    CHECK(ir_take_key() == KEY_NONE);

    /* 5. repeat code: lead 9 ms + 2.25 ms, no payload */
    ir_reset();
    uint32_t ok_before = ir_frames_ok();
    CHECK(ir_feed_edge(0, NEC_LEAD_MARK) == 0);
    CHECK(ir_feed_edge(1, NEC_REPEAT_SPACE) == 0);
    CHECK(ir_frames_ok() == ok_before + 1u);

    /* 6. absurd timings never resurrect a stale key */
    ir_reset();
    CHECK(ir_feed_edge(0, 300) == 0);
    CHECK(ir_feed_edge(1, 20000) == 0);
    CHECK(ir_take_key() == KEY_NONE);

    CHECK(strcmp(ir_key_name(KEY_MENU), "MENU") == 0);
    hal_printf("%s: %d failure(s), ok=%u bad=%u\n", g_fail ? "FAILED" : "PASS", g_fail,
               (unsigned)ir_frames_ok(), (unsigned)ir_frames_bad());
    return g_fail ? 1 : 0;
}
