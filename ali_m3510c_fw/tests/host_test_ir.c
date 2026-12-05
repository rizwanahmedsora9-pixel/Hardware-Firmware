/* Hosted test for IR input: NEC edge-timing decoder (synthetic timings) AND the
 * the SoC's M6303 IR receiver, whose run-length FIFO at 0xB8018101/0xB8018108
 * feeds the same NEC edge decoder as the GPIO fallback (via the host reg mock).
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

/* Mock IRC receive FIFO. The host register array is plain storage, so the
 * read-to-pop / write-1-to-clear behaviour of 0xB8018101..8 is supplied by a
 * trap installed with hal_host_register_trap() (drivers/hal_ali3510c.c). */
#define MOCK_FIFO_BYTES 4096u                   /* a NEC frame is ~135 bytes */
static uint8_t  mock_fifo[MOCK_FIFO_BYTES];
static uint32_t mock_len, mock_pos, mock_status, mock_overflow;

static uint8_t mock_ir_read(uint32_t addr)
{
    switch (addr - IR_MMIO_BASE) {
    case 0x01: return (uint8_t)(mock_len - mock_pos);
    case 0x08: return mock_pos < mock_len ? mock_fifo[mock_pos++] : 0;
    case 0x07: return (uint8_t)mock_status;
    default:   return 0;
    }
}

static void mock_ir_write(uint32_t addr, uint8_t v)
{
    if (addr - IR_MMIO_BASE == 0x07) mock_status &= (uint32_t)~v;   /* write 1 to clear */
}

static void ir_mock_install(void)
{
    hal_host_register_trap(IR_MMIO_BASE, 0x20, mock_ir_read, mock_ir_write);
}

static void ir_mock_rlc_reset(void)
{
    mock_len = mock_pos = 0;
    mock_status = 0;
    mock_overflow = 0;
    ir_flush();
}

/* One run at `level` for `us`, split into 127-tick bytes like the hardware. */
static void ir_mock_rlc(int level, uint32_t us)
{
    uint32_t ticks = (us + 4u) / 8u;                 /* 8 us per tick */
    if (ticks == 0) ticks = 1;
    while (ticks) {
        uint32_t n = ticks > 0x7Fu ? 0x7Fu : ticks;
        if (mock_len >= MOCK_FIFO_BYTES) { mock_overflow++; return; }
        mock_fifo[mock_len++] = (uint8_t)((level ? 0x80u : 0u) | n);
        mock_status |= 0x02u;                       /* frame received */
        ticks -= n;
    }
}

/* Queue one NEC frame into the mock IRC FIFO the way the hardware receiver
 * does: run-length bytes, bit7 the line level, bits6..0 a count of 8 us ticks. */
static void push_nec(uint8_t addr, uint8_t cmd)
{
    uint32_t pattern[4] = { addr, (uint8_t)~addr, cmd, (uint8_t)~cmd };
    ir_mock_rlc(1, 20000);                /* idle before the frame             */
    ir_mock_rlc(0, 9000);                 /* leader mark                       */
    ir_mock_rlc(1, 4500);                 /* leader space                      */
    for (int b = 0; b < 4; b++) {
        for (int bit = 0; bit < 8; bit++) {
            ir_mock_rlc(0, 560);
            ir_mock_rlc(1, ((pattern[b] >> bit) & 1u) ? 1690u : 560u);
        }
    }
    ir_mock_rlc(0, 560);                  /* stop mark                         */
    ir_mock_rlc(1, 20000);                /* trailing idle: retires the frame  */
}

/* One NEC frame with NO inter-frame idle after it, which is what a receiver
 * that only reports edges hands over: the next frame's 9 ms lead mark follows
 * the 560 us stop mark directly. The first frame in a sequence may carry a
 * trailing idle; every later one must not, or the bug below stays hidden. */
static void push_nec_no_idle(uint8_t addr, uint8_t cmd, int leading_idle)
{
    uint32_t pattern[4] = { addr, (uint8_t)~addr, cmd, (uint8_t)~cmd };
    if (leading_idle) ir_mock_rlc(1, 20000);
    ir_mock_rlc(0, 9000);
    ir_mock_rlc(1, 4500);
    for (int b = 0; b < 4; b++)
        for (int bit = 0; bit < 8; bit++) {
            ir_mock_rlc(0, 560);
            ir_mock_rlc(1, ((pattern[b] >> bit) & 1u) ? 1690u : 560u);
        }
    ir_mock_rlc(0, 560);                  /* stop mark, then straight on      */
}

/* A held button's NEC repeat frame: leader, 2.25 ms space, stop mark. */
static void push_nec_repeat(void)
{
    ir_mock_rlc(1, 20000);
    ir_mock_rlc(0, 9000);
    ir_mock_rlc(1, 2250);
    ir_mock_rlc(0, 560);
    ir_mock_rlc(1, 20000);
}

static void test_mmio_fifo(void)
{
    ir_init();
    ir_set_backend(IR_BACKEND_MMIO);
    ir_mock_rlc_reset();

    /* The CH455 mailbox and the IR receiver must be distinct register blocks. */
    REG32(CH455_MMIO_DATA) = 0x1234u;
    REG8(IR_REG_STATUS) = 0;
    CHECK(REG32(CH455_MMIO_DATA) == 0x1234u);
    CHECK(IR_REG_STATUS == (0xB8018100UL + 0x01UL));      /* M6303 IRC, not 0xB8080004 */
    CHECK(IR_REG_SCANCODE == (0xB8018100UL + 0x08UL));

    ir_event_t ev;
    memset(&ev, 0, sizeof ev);

    /* MENU (0x09) decodes from run lengths and is delivered exactly once. */
    push_nec(0x00, 0x09);
    CHECK(ir_poll(&ev) == 1);
    CHECK(ev.cmd == 0x09u && ev.key == KEY_MENU && ev.repeat == 0);
    CHECK(ir_poll(&ev) == 0);                  /* FIFO drained: nothing left   */

    /* The same key pressed again is a *second* press, not a repeat: a full
     * 32-bit frame carries a payload, so no time gate may swallow it. */
    push_nec(0x00, 0x09);
    CHECK(ir_poll(&ev) == 1 && ev.cmd == 0x09u && ev.repeat == 0);

    /* DOWN (0x19) and EXIT (0x45) decode the same way. */
    push_nec(0x00, 0x19);
    CHECK(ir_poll(&ev) == 1 && ev.key == KEY_DOWN);
    push_nec(0x00, 0x45);
    CHECK(ir_poll(&ev) == 1 && ev.key == KEY_EXIT);

    /* A held DOWN sends NEC repeat frames: they repeat at the gated rate. */
    ir_init();
    ir_mock_rlc_reset();
    push_nec(0x00, 0x19);
    CHECK(ir_poll(&ev) == 1 && ev.key == KEY_DOWN && ev.repeat == 0);
    push_nec_repeat();
    CHECK(ir_poll(&ev) == 0);                  /* inside the 380 ms delay      */

    /* ...but a held MENU never repeats, however many repeat frames arrive. */
    ir_init();
    ir_mock_rlc_reset();
    push_nec(0x00, 0x09);
    CHECK(ir_poll(&ev) == 1 && ev.key == KEY_MENU);
    push_nec_repeat();
    CHECK(ir_poll(&ev) == 0);

    /* Corrupt complement byte: rejected as noise, never delivered as a key. */
    ir_init();
    ir_mock_rlc_reset();
    uint32_t bad0 = ir_frames_bad();
    ir_mock_rlc(1, 20000); ir_mock_rlc(0, 9000); ir_mock_rlc(1, 4500);
    {   /* address, then a WRONG ~address: the complement check must catch it */
        uint32_t pattern[4] = { 0x00u, 0x5Au, 0x44u, (uint8_t)~0x44u };
        for (int b = 0; b < 4; b++)
            for (int bit = 0; bit < 8; bit++) {
                ir_mock_rlc(0, 560);
                ir_mock_rlc(1, ((pattern[b] >> bit) & 1u) ? 1690u : 560u);
            }
    }
    ir_mock_rlc(0, 560); ir_mock_rlc(1, 20000);
    CHECK(ir_poll(&ev) == 0);
    CHECK(ir_frames_bad() > bad0);

    /* The IRC's "frame received" status bit is acknowledged, never mistaken for
     * an error: an empty FIFO with the bit set must not invent a key. */
    bad0 = ir_frames_bad();
    mock_status = IR_STATUS_ERROR;
    CHECK(ir_poll(&ev) == 0);
    CHECK(ir_frames_bad() == bad0);
    CHECK(mock_status == 0);                   /* write-1-to-clear took it */

    ir_mock_rlc_reset();
    CHECK(mock_overflow == 0);                 /* the fixture never dropped a byte */
    REG32(CH455_MMIO_DATA) = 0;
}

/* Regression: a frame whose predecessor ended without an inter-frame idle.
 *
 * The decoder used to sit in ST_END after a complete frame and only leave it on
 * an idle longer than the lead space. The M6303 FIFO delivers no such run
 * between two frames (and a handset repeats faster than that), so every frame
 * after the first was decoded *while* in ST_END and discarded. On the box that
 * is: the first key after power-on works, then the remote appears dead.
 * Observed in AliSimulator (MENU 0x09 and DOWN 0x19 decoded, 0x40/0x44/0x45
 * silently dropped, s_bad stuck at 32). */
static void test_back_to_back_frames(void)
{
    ir_event_t ev;
    memset(&ev, 0, sizeof ev);
    ir_init();
    ir_set_backend(IR_BACKEND_MMIO);
    ir_mock_rlc_reset();

    const uint8_t keys[5] = { 0x09, 0x19, 0x40, 0x44, 0x45 };
    const uint16_t want[5] = { KEY_MENU, KEY_DOWN, KEY_UP, KEY_OK, KEY_EXIT };

    /* The first frame gets the power-on idle; every later one follows its
     * predecessor's stop mark with no idle run in between. The FIFO is drained
     * between frames the way the firmware drains it (~90 bytes per frame), so
     * its 8-bit count never has to hold more than one frame. */
    for (int i = 0; i < 5; i++) {
        push_nec_no_idle(0x00, keys[i], i == 0);
        int got = ir_poll(&ev);
        CHECK(got == 1);
        CHECK(ev.cmd == keys[i]);
        CHECK(ev.key == want[i]);
        CHECK(ev.repeat == 0);
    }
    CHECK(ir_poll(&ev) == 0);                  /* nothing invented afterwards  */
    CHECK(ir_frames_bad() == 0);               /* none of them was "noise"     */

    /* The same sequence again, this time with each frame's own trailing idle:
     * the old path must not have been traded for a new one. */
    ir_init();
    ir_mock_rlc_reset();
    for (int i = 0; i < 5; i++) {
        push_nec(0x00, keys[i]);
        CHECK(ir_poll(&ev) == 1 && ev.cmd == keys[i]);
    }
    CHECK(ir_frames_bad() == 0);
}

int main(void)
{
    ir_mock_install();
    test_spec_scancodes();
    test_mmio_fifo();
    test_back_to_back_frames();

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
