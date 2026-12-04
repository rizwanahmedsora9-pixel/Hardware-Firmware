#include "app/parental_lock.h"
#include "app/flash_db.h"
#include "drivers/hal_ali3510c.h"
#include "os/libc_min.h"

static uint8_t  s_attempts;
static uint32_t s_lockout_until;      /* in hal_millis() domain */
static uint32_t s_lockout_ms;
static int      s_unlocked_ch = -1;

int pl_init(void)
{
    s_attempts = 0;
    s_lockout_until = 0;
    s_lockout_ms = 0;
    s_unlocked_ch = -1;
    return 0;
}

int pl_parse_pin(const char *text, uint8_t out[4])
{
    if (!text || !out) return -1;
    for (int i = 0; i < 4; i++) {
        if (text[i] < '0' || text[i] > '9') return -1;
        out[i] = (uint8_t)(text[i] - '0');
    }
    return (text[4] == '\0') ? 0 : -1;
}

int pl_enabled(void)
{
    for (int i = 0; i < PIN_LEN; i++) if (g_db.pin[i]) return 1;
    return 0;
}

uint8_t pl_attempts_left(void)
{
    return (uint8_t)((s_attempts >= PL_MAX_ATTEMPTS) ? 0 : (PL_MAX_ATTEMPTS - s_attempts));
}

uint32_t pl_lockout_remaining_ms(void)
{
    uint32_t now = hal_millis();
    if ((int32_t)(s_lockout_until - now) <= 0) return 0;
    return s_lockout_until - now;
}

void pl_relock(void)
{
    s_unlocked_ch = -1;
}

int pl_verify(const char *pin4)
{
    if (!pl_enabled()) return 0;                 /* no PIN configured */
    if (pl_lockout_remaining_ms() > 0) return -2;
    if (!pin4) return -1;

    int ok = 1;
    for (int i = 0; i < PIN_LEN; i++) {
        if (pin4[i] < '0' || pin4[i] > '9') return -1;
        if ((uint8_t)(pin4[i] - '0') != g_db.pin[i]) ok = 0;
    }

    if (ok) {
        s_attempts = 0;
        s_lockout_ms = 0;
        return 0;
    }

    if (s_attempts < 255) s_attempts++;
    if (s_attempts >= PL_MAX_ATTEMPTS) {
        /* 1 min, 2 min, 4 min ... capped at an hour so a child cannot walk away
         * from the box for a day. */
        s_lockout_ms = s_lockout_ms ? s_lockout_ms * 2u : PL_BASE_LOCKOUT_MS;
        if (s_lockout_ms > 3600000u) s_lockout_ms = 3600000u;
        s_lockout_until = hal_millis() + s_lockout_ms;
        hal_printf("[pin] too many attempts, locked for %u s\n",
                   (unsigned)(s_lockout_ms / 1000u));
    }
    return -3;
}

int pl_set_pin(const char *current, const char *new_pin4)
{
    if (pl_enabled() && pl_verify(current) != 0) return -1;
    if (pl_parse_pin(new_pin4, g_db.pin) != 0) return -2;
    s_attempts = 0;
    s_lockout_ms = 0;
    s_lockout_until = 0;
    if (!pl_enabled()) hal_printf("[pin] parental lock disabled (0000)\n");
    return 0;
}

int pl_channel_locked(int ch_idx)
{
    if (ch_idx < 0 || ch_idx >= (int)g_db.num_channels) return 0;
    if (!pl_enabled()) return 0;
    return (g_db.channels[ch_idx].flags & CH_FLAG_LOCKED) ? 1 : 0;
}

int pl_unlock_session(int ch_idx)
{
    if (!pl_channel_locked(ch_idx)) return -1;
    s_unlocked_ch = ch_idx;
    return 0;
}

int pl_session_unlocked(int ch_idx)
{
    return s_unlocked_ch == ch_idx;
}

void pl_tick(uint32_t now_ms)
{
    if (s_lockout_until && (int32_t)(now_ms - s_lockout_until) >= 0) {
        s_lockout_until = 0;
        s_attempts = 0;               /* fresh window of five attempts */
    }
}
