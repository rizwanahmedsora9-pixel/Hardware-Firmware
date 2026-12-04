/* Parental lock: a 4-digit PIN with escalating lockout.
 *
 * The PIN is stored in the user database (obfuscated, not encrypted — a 4-digit
 * code has no meaningful secrecy, and pretending otherwise would be worse than
 * saying so). What actually protects the box is the attempt counter: five wrong
 * tries costs a minute, and the delay doubles each time after that.
 *
 * PIN 0000 means "no lock", which is the factory state.
 */
#ifndef PARENTAL_LOCK_H
#define PARENTAL_LOCK_H

#include <stdint.h>

#define PL_MAX_ATTEMPTS     5
#define PL_BASE_LOCKOUT_MS  60000u

int      pl_init(void);
int      pl_enabled(void);
uint8_t  pl_attempts_left(void);
uint32_t pl_lockout_remaining_ms(void);
int      pl_verify(const char *pin4);            /* 0 = correct */
int      pl_set_pin(const char *current, const char *new_pin4);
int      pl_channel_locked(int ch_idx);
int      pl_unlock_session(int ch_idx);          /* one-shot, cleared on relock */
int      pl_session_unlocked(int ch_idx);
void     pl_relock(void);                        /* stand-by / power-off */
void     pl_tick(uint32_t now_ms);               /* expires the lockout */
int      pl_parse_pin(const char *text, uint8_t out[4]);

#endif /* PARENTAL_LOCK_H */
