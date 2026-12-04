/* Hosted test for the NEC decoder: synthetic edge timings, no hardware.
 * Covers a good frame, the repeat code, a corrupted complement pair, and jitter
 * at the edge of the tolerance window. */
#include "drivers/driver_ir.h"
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

int main(void)
{
    ir_init();

    /* 1. a clean POWER press */
    CHECK(feed_frame(0x00, 0x45, 0) == 1);
    CHECK(ir_take_key() == KEY_POWER);
    CHECK(ir_take_key() == KEY_NONE);

    /* 2. volume up and a digit */
    CHECK(feed_frame(0x00, 0x15, 0) == 1);
    CHECK(ir_take_key() == KEY_VOL_UP);
    CHECK(feed_frame(0x00, 0x18, 0) == 1);
    CHECK(ir_take_key() == KEY_2);

    /* 3. 10 % jitter still decodes (real handsets are not precise) */
    CHECK(feed_frame(0x00, 0x44, 10) == 1);
    CHECK(ir_take_key() == KEY_OK);

    /* 4. broken complement = noise, must be rejected and must not produce a key */
    uint32_t bad_before = ir_frames_bad();
    {
        int done = 0;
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
    CHECK(ir_frames_ok() == ok_before + 1);

    /* 6. absurd timings never resurrect a stale key */
    ir_reset();
    CHECK(ir_feed_edge(0, 300) == 0);
    CHECK(ir_feed_edge(1, 20000) == 0);
    CHECK(ir_take_key() == KEY_NONE);

    CHECK(ir_key_name(KEY_MENU) != 0);
    hal_printf("%s: %d failure(s), ok=%u bad=%u\n", g_fail ? "FAILED" : "PASS", g_fail,
               (unsigned)ir_frames_ok(), (unsigned)ir_frames_bad());
    return g_fail ? 1 : 0;
}
