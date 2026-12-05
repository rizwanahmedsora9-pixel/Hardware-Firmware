/* IR remote driver: hardware scancode FIFO (0xB8080004/0xB8080008) with safe
 * repeat gating, plus the software NEC edge-timing decoder on GPIO. */
#include "drivers/driver_ir.h"
#include "drivers/hal_ali3510c.h"
#include "os/libc_min.h"

typedef struct { uint8_t cmd; uint16_t key; } ir_map_t;

/* Verified scancodes from the project specification:
 *   0x09 MENU, 0x40 UP, 0x19 DOWN, 0x44 OK, 0x45 EXIT. */
static const ir_map_t k_spec_map[] = {
    { 0x09, KEY_MENU },
    { 0x40, KEY_UP },
    { 0x19, KEY_DOWN },
    { 0x44, KEY_OK },
    { 0x45, KEY_EXIT },
};

/* STARTING HYPOTHESES for the remaining ALi handset buttons [speculative].
 * No capture from this unit's handset exists yet: ir_learn(1) prints every raw
 * scancode on the UART so this table can be replaced with measured values. */
static const ir_map_t k_unverified_map[] = {
    { 0x46, KEY_POWER },   { 0x15, KEY_LEFT },    { 0x1C, KEY_RIGHT },
    { 0x42, KEY_VOL_UP },  { 0x43, KEY_VOL_DOWN },{ 0x1A, KEY_CH_UP },
    { 0x1E, KEY_CH_DOWN }, { 0x10, KEY_MUTE },    { 0x18, KEY_INFO },
    { 0x0C, KEY_EPG },     { 0x08, KEY_FAV },     { 0x1F, KEY_SAT },
    { 0x0E, KEY_AUDIO },   { 0x04, KEY_LIST },    { 0x0F, KEY_TTX },
    { 0x48, KEY_RED },     { 0x49, KEY_GREEN },   { 0x4A, KEY_YELLOW },
    { 0x4B, KEY_BLUE },
    { 0x16, KEY_0 },       { 0x17, KEY_1 },       { 0x14, KEY_2 },
    { 0x1D, KEY_3 },       { 0x12, KEY_4 },       { 0x13, KEY_5 },
    { 0x3E, KEY_6 },       { 0x11, KEY_7 },       { 0x20, KEY_8 },
    { 0x21, KEY_9 },
};

typedef enum { ST_IDLE, ST_LEAD, ST_BITS, ST_END } ir_state_t;

/* Default backend is the non-blocking MMIO scancode FIFO. Boards whose IR pin
 * is wired to the NEC GPIO fallback can build with -DIR_DEFAULT_BACKEND=2 (BOTH)
 * or 1 (NEC_GPIO). poll_nec_gpio() busy-samples up to 4 ms per call, so BOTH is
 * only recommended once the MMIO block is confirmed absent on silicon. */
#ifndef IR_DEFAULT_BACKEND
#define IR_DEFAULT_BACKEND    IR_BACKEND_MMIO
#endif

static ir_backend_t s_backend = IR_DEFAULT_BACKEND;
static ir_state_t   s_state;
static uint32_t     s_bits;
static uint8_t      s_bytes[4];
static uint32_t     s_ok, s_bad;
static uint16_t     s_key;
static uint8_t      s_last_addr, s_last_cmd;
static int          s_learn;
static int          s_last_level = 1;
static uint32_t     s_edge_ticks;      /* 50 us sampling ticks since the last edge */

/* MMIO hold/repeat tracking. */
static uint8_t      s_mmio_held;
static uint8_t      s_mmio_code;
static uint32_t     s_mmio_next_repeat;

static int near(uint32_t actual, uint32_t nominal)
{
    uint32_t tol = nominal * NEC_TOLERANCE_PCT / 100u;
    return (actual + tol >= nominal) && (actual <= nominal + tol);
}

uint16_t ir_map_scancode(uint8_t cmd)
{
    for (uint32_t i = 0; i < sizeof k_spec_map / sizeof k_spec_map[0]; i++)
        if (k_spec_map[i].cmd == cmd) return k_spec_map[i].key;
    for (uint32_t i = 0; i < sizeof k_unverified_map / sizeof k_unverified_map[0]; i++)
        if (k_unverified_map[i].cmd == cmd) return k_unverified_map[i].key;
    return KEY_NONE;
}

int ir_key_can_repeat(uint16_t key)
{
    switch (key) {
    case KEY_UP: case KEY_DOWN: case KEY_LEFT: case KEY_RIGHT:
    case KEY_VOL_UP: case KEY_VOL_DOWN: case KEY_CH_UP: case KEY_CH_DOWN:
        return 1;
    default:
        /* OK/MENU/EXIT/POWER/MUTE/digits must fire once per physical press so a
         * held button can never double-confirm a firmware upgrade or delete. */
        return 0;
    }
}

void ir_reset(void)
{
    s_state = ST_IDLE;
    s_bits = 0;
    memset(s_bytes, 0, sizeof s_bytes);
}

int ir_init(void)
{
    ir_reset();
    s_ok = s_bad = 0;
    s_key = KEY_NONE;
    s_learn = 0;
    s_mmio_held = 0;
    s_mmio_code = 0;
    s_mmio_next_repeat = 0;
    s_backend = IR_DEFAULT_BACKEND;
    REG32(IR_GPIO_DIR) &= ~(1u << IR_GPIO_BIT);      /* GPIO fallback: input */
    ir_flush();
    return 0;
}

void ir_set_backend(ir_backend_t backend)
{
    s_backend = backend;
    ir_flush();
}

ir_backend_t ir_get_backend(void) { return s_backend; }

void ir_flush(void)
{
    ir_reset();
    s_key = KEY_NONE;
    s_mmio_held = 0;
    /* Drain up to 16 stale FIFO entries in case the controller queued frames
     * during boot or a flash operation; bound the loop against a stuck READY. */
    if (s_backend == IR_BACKEND_MMIO || s_backend == IR_BACKEND_BOTH) {
        for (int i = 0; i < 16 && (REG32(IR_REG_STATUS) & IR_STATUS_READY); i++)
            (void)REG32(IR_REG_SCANCODE);
    }
}

int ir_learn(int on)
{
    s_learn = on ? 1 : 0;
    hal_printf("[ir] learn mode %s\n", on ? "ON - press keys" : "off");
    return 0;
}

uint32_t ir_frames_ok(void)  { return s_ok; }
uint32_t ir_frames_bad(void) { return s_bad; }

uint16_t ir_take_key(void)
{
    uint16_t k = s_key;
    s_key = KEY_NONE;
    return k;
}

const char *ir_key_name(uint16_t key)
{
    switch (key) {
    case KEY_NONE: return "NONE";       case KEY_POWER: return "POWER";
    case KEY_MENU: return "MENU";       case KEY_OK: return "OK";
    case KEY_UP: return "UP";           case KEY_DOWN: return "DOWN";
    case KEY_LEFT: return "LEFT";       case KEY_RIGHT: return "RIGHT";
    case KEY_EXIT: return "EXIT";       case KEY_INFO: return "INFO";
    case KEY_VOL_UP: return "VOL+";     case KEY_VOL_DOWN: return "VOL-";
    case KEY_CH_UP: return "CH+";       case KEY_CH_DOWN: return "CH-";
    case KEY_MUTE: return "MUTE";       case KEY_EPG: return "EPG";
    case KEY_FAV: return "FAV";         case KEY_SAT: return "SAT";
    case KEY_AUDIO: return "AUDIO";     case KEY_LIST: return "LIST";
    case KEY_TTX: return "TTX";         case KEY_RED: return "RED";
    case KEY_GREEN: return "GREEN";     case KEY_YELLOW: return "YELLOW";
    case KEY_BLUE: return "BLUE";
    case KEY_0: return "0"; case KEY_1: return "1"; case KEY_2: return "2";
    case KEY_3: return "3"; case KEY_4: return "4"; case KEY_5: return "5";
    case KEY_6: return "6"; case KEY_7: return "7"; case KEY_8: return "8";
    case KEY_9: return "9";
    default: return "?";
    }
}

/* One edge: `level` is the line state *during* the interval (0 = carrier on),
 * duration_us is how long it lasted. Returns 1 when a full frame is decoded. */
int ir_feed_edge(int level, uint32_t duration_us)
{
    int complete = 0;

    if (s_state == ST_IDLE) {
        if (!level && near(duration_us, NEC_LEAD_MARK)) s_state = ST_LEAD;
        else if (!level) s_bad++;
        return 0;
    }

    if (s_state == ST_LEAD) {
        if (level) {
            if (near(duration_us, NEC_LEAD_SPACE)) {
                s_state = ST_BITS; s_bits = 0;
                memset(s_bytes, 0, sizeof s_bytes);
            } else if (near(duration_us, NEC_REPEAT_SPACE)) {
                s_ok++;
                s_state = ST_END;          /* repeat frame: no payload */
            } else {
                s_bad++; ir_reset();
            }
        } else {
            s_bad++; ir_reset();
        }
        return 0;
    }

    if (s_state == ST_BITS) {
        if (!level) {                      /* mark between bits: always 560 us */
            if (!near(duration_us, NEC_BIT_MARK)) { s_bad++; ir_reset(); }
            return 0;
        }
        uint32_t bit;
        if (near(duration_us, NEC_ZERO_SPACE))      bit = 0;
        else if (near(duration_us, NEC_ONE_SPACE))  bit = 1;
        else { s_bad++; ir_reset(); return 0; }

        /* NEC is LSB-first, four bytes: address, ~address, command, ~command. */
        s_bytes[s_bits >> 3] |= (uint8_t)(bit << (s_bits & 7u));

        if (++s_bits == 32) {
            uint8_t addr = s_bytes[0];
            uint8_t cmd  = s_bytes[2];
            /* Complement check: a frame that fails this is noise, and noise must
             * never move the volume or change channel. */
            if ((uint8_t)(s_bytes[1] ^ (uint8_t)~addr) || (s_bytes[3] ^ (uint8_t)~cmd)) {
                s_bad++; ir_reset(); return 0;
            }
            s_ok++;
            s_last_addr = addr;
            s_last_cmd  = cmd;
            s_key = ir_map_scancode(cmd);
            if (s_learn) {
                hal_printf("[ir] nec addr 0x%02X cmd 0x%02X -> %s\n",
                           addr, cmd, ir_key_name(s_key));
            }
            s_state = ST_END;
            complete = 1;
        }
        return complete;
    }

    /* ST_END: wait for the line to idle so the next frame starts clean. */
    if (level && duration_us > NEC_LEAD_MARK / 2u) ir_reset();
    return 0;
}

/* Hardware IR block: poll status at 0xB8080004, read scancode at 0xB8080008. */
static int poll_mmio(ir_event_t *ev)
{
    uint32_t st = REG32(IR_REG_STATUS);
    if (!(st & IR_STATUS_READY)) {
        s_mmio_held = 0;                 /* key released / FIFO empty */
        return 0;
    }

    uint8_t code = (uint8_t)(REG32(IR_REG_SCANCODE) & 0xFFu);
    if (st & IR_STATUS_ERROR) {
        s_bad++;
        s_mmio_held = 0;
        return 0;
    }

    uint16_t key = ir_map_scancode(code);
    uint32_t now = hal_millis();
    int repeat = 0;

    if (s_mmio_held && s_mmio_code == code) {
        /* Same code still present: either a held key on a level-latched block
         * or a hardware repeat frame. Gate it so OK/EXIT/MENU never repeat and
         * navigation repeats at a controlled rate. */
        if (!ir_key_can_repeat(key) || (int32_t)(now - s_mmio_next_repeat) < 0)
            return 0;
        repeat = 1;
        s_mmio_next_repeat = now + IR_REPEAT_RATE_MS;
        s_ok++;
    } else {
        s_mmio_held = 1;
        s_mmio_code = code;
        s_mmio_next_repeat = now + IR_REPEAT_DELAY_MS;
        s_ok++;
    }

    if (s_learn)
        hal_printf("[ir] mmio scancode 0x%02X -> %s%s\n",
                   code, ir_key_name(key), repeat ? " (repeat)" : "");

    if (ev) {
        ev->addr = 0;
        ev->cmd = code;
        ev->key = key;
        ev->repeat = (uint8_t)repeat;
    }
    return 1;
}

/* Software NEC fallback: sample in short slices (<= 4 ms) so a 68 ms NEC frame
 * is captured across several calls and the OSD/demux keep running. */
static int poll_nec_gpio(ir_event_t *ev)
{
    for (int i = 0; i < 80; i++) {
        uint32_t v = REG32(IR_GPIO_DATA);
        int level = (int)((v >> IR_GPIO_BIT) & 1u);
#if IR_ACTIVE_LOW
        level = !level;
#endif
        if (level != s_last_level) {
            uint32_t dur = s_edge_ticks * 50u;
            if (dur == 0) dur = 50u;
            int done = ir_feed_edge(s_last_level, dur);
            s_last_level = level;
            s_edge_ticks = 0;
            if (done && ev) {
                ev->addr = s_last_addr;
                ev->cmd = s_last_cmd;
                ev->key = s_key;
                ev->repeat = 0;
                s_key = KEY_NONE;
                return 1;
            }
        } else {
            s_edge_ticks++;
        }
        hal_delay_us(50);
    }
    return 0;
}

int ir_poll(ir_event_t *ev)
{
    if (s_backend == IR_BACKEND_MMIO || s_backend == IR_BACKEND_BOTH) {
        if (poll_mmio(ev)) return 1;
    }
    if (s_backend == IR_BACKEND_NEC_GPIO || s_backend == IR_BACKEND_BOTH)
        return poll_nec_gpio(ev);
    return 0;
}
