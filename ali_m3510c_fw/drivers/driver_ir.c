#include "drivers/driver_ir.h"
#include "drivers/hal_ali3510c.h"
#include "os/libc_min.h"

/* Start map for the F1F2 handset. NEC command bytes, address 0x00. These are the
 * conventional values used by this remote family; ir_learn(1) prints the truth
 * for the actual handset in about ten seconds of button pressing. */
typedef struct { uint8_t cmd; uint16_t key; } ir_map_t;

static const ir_map_t k_map[] = {
    { 0x45, KEY_POWER },   { 0x46, KEY_MENU },    { 0x47, KEY_EXIT },
    { 0x44, KEY_OK },      { 0x40, KEY_UP },      { 0x41, KEY_DOWN },
    { 0x07, KEY_LEFT },    { 0x06, KEY_RIGHT },
    { 0x43, KEY_INFO },    { 0x15, KEY_VOL_UP },  { 0x1C, KEY_VOL_DOWN },
    { 0x10, KEY_CH_UP },   { 0x11, KEY_CH_DOWN }, { 0x0D, KEY_MUTE },
    { 0x5A, KEY_EPG },     { 0x08, KEY_FAV },     { 0x1E, KEY_SAT },
    { 0x5B, KEY_AUDIO },   { 0x09, KEY_LIST },    { 0x5C, KEY_TTX },
    { 0x56, KEY_RED },     { 0x57, KEY_GREEN },   { 0x58, KEY_YELLOW },
    { 0x59, KEY_BLUE },
    { 0x16, KEY_0 },       { 0x17, KEY_1 },       { 0x18, KEY_2 },
    { 0x19, KEY_3 },       { 0x1A, KEY_4 },       { 0x1B, KEY_5 },
    { 0x1E + 0x20, KEY_6 },{ 0x1F, KEY_7 },       { 0x20, KEY_8 },
    { 0x21, KEY_9 },
};

typedef enum { ST_IDLE, ST_LEAD, ST_BITS, ST_END } ir_state_t;

static ir_state_t s_state;
static uint32_t s_bits;
static uint8_t  s_bytes[4];
static uint32_t s_ok, s_bad;
static uint16_t s_key;
static uint8_t  s_last_addr, s_last_cmd;
static int      s_learn;
static int      s_last_level = 1;
static uint32_t s_edge_ticks;      /* 50 us sampling ticks since the last edge */

static int near(uint32_t actual, uint32_t nominal)
{
    uint32_t tol = nominal * NEC_TOLERANCE_PCT / 100u;
    return (actual + tol >= nominal) && (actual <= nominal + tol);
}

static uint16_t map_cmd(uint8_t cmd, uint8_t addr)
{
    (void)addr;                        /* single-address remote; keep for extensibility */
    for (uint32_t i = 0; i < sizeof k_map / sizeof k_map[0]; i++)
        if (k_map[i].cmd == cmd) return k_map[i].key;
    return KEY_NONE;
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
    REG32(IR_GPIO_DIR) &= ~(1u << IR_GPIO_BIT);      /* input */
    return 0;
}

int ir_learn(int on)
{
    s_learn = on ? 1 : 0;
    hal_printf("[ir] learn mode %s\n", on ? "ON — press keys" : "off");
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
    case KEY_POWER: return "POWER";     case KEY_MENU: return "MENU";
    case KEY_OK: return "OK";           case KEY_UP: return "UP";
    case KEY_DOWN: return "DOWN";       case KEY_LEFT: return "LEFT";
    case KEY_RIGHT: return "RIGHT";     case KEY_EXIT: return "EXIT";
    case KEY_INFO: return "INFO";       case KEY_VOL_UP: return "VOL+";
    case KEY_VOL_DOWN: return "VOL-";   case KEY_CH_UP: return "CH+";
    case KEY_CH_DOWN: return "CH-";     case KEY_MUTE: return "MUTE";
    case KEY_EPG: return "EPG";         case KEY_FAV: return "FAV";
    case KEY_SAT: return "SAT";         case KEY_AUDIO: return "AUDIO";
    case KEY_LIST: return "LIST";       case KEY_TTX: return "TTX";
    case KEY_RED: return "RED";         case KEY_GREEN: return "GREEN";
    case KEY_YELLOW: return "YELLOW";   case KEY_BLUE: return "BLUE";
    case KEY_0: return "0"; case KEY_1: return "1"; case KEY_2: return "2";
    case KEY_3: return "3"; case KEY_4: return "4"; case KEY_5: return "5";
    case KEY_6: return "6"; case KEY_7: return "7"; case KEY_8: return "8";
    case KEY_9: return "9";
    default: return "?";
    }
}

/* One edge: `level` is the line state *during* the interval, duration_us is how
 * long it lasted. Returns 1 when a complete frame has been decoded. */
int ir_feed_edge(int level, uint32_t duration_us)
{
    int complete = 0;

    if (s_state == ST_IDLE) {
        if (!level && near(duration_us, NEC_LEAD_MARK)) {
            s_state = ST_LEAD;
        } else if (!level) {
            s_bad++;
        }
        return 0;
    }

    if (s_state == ST_LEAD) {
        if (level) {
            if (near(duration_us, NEC_LEAD_SPACE)) {
                s_state = ST_BITS; s_bits = 0;
                memset(s_bytes, 0, sizeof s_bytes);
            } else if (near(duration_us, NEC_REPEAT_SPACE)) {
                s_ok++;
                s_state = ST_END;          /* repeat: same key, no payload */
                complete = 0;
            } else {
                s_bad++; ir_reset();
            }
        } else {
            s_bad++; ir_reset();
        }
        return complete;
    }

    if (s_state == ST_BITS) {
        if (!level) {                      /* mark between bits: always 560us */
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
            if ((uint8_t)(s_bytes[1] ^ (uint8_t)~addr) || (uint8_t)(s_bytes[3] ^ (uint8_t)~cmd)) {
                s_bad++; ir_reset(); return 0;
            }
            s_ok++;
            s_last_addr = addr;
            s_last_cmd  = cmd;
            s_key = map_cmd(cmd, addr);
            if (s_learn) {
                hal_printf("[ir] addr 0x%02X cmd 0x%02X -> %s\n",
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

int ir_poll(ir_event_t *ev)
{
    /* Sample in short slices (<= 4 ms) so a 68 ms NEC frame is captured across
     * several calls and the OSD/demux keep running. Duration of each level comes
     * from the number of ticks since the previous transition: with a fixed 50 us
     * step that is accurate to ~5 %, which is well inside NEC's window. */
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
