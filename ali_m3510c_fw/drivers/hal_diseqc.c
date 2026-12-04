#include "drivers/hal_diseqc.h"
#include "drivers/hal_tuner.h"
#include "drivers/hal_ali3510c.h"

#define T_UNIT_US   500u    /* one bit time unit */
#define DISEQC_GAP  15u     /* ms between commands, Eutelsat minimum is 15 ms */

static void bit_one(void)  { tuner_set_tone22k(1); hal_delay_us(T_UNIT_US); tuner_set_tone22k(0); hal_delay_us(T_UNIT_US); }
static void bit_zero(void) { tuner_set_tone22k(1); hal_delay_us(T_UNIT_US / 2); tuner_set_tone22k(0); hal_delay_us(T_UNIT_US / 2); }

static uint8_t even_parity(uint8_t v)
{
    uint8_t p = 0;
    for (int i = 0; i < 8; i++) p ^= (uint8_t)((v >> i) & 1u);
    return p;
}

static void send_byte(uint8_t b)
{
    for (int i = 0; i < 8; i++) {
        if ((b >> i) & 1u) bit_one(); else bit_zero();
    }
    if (even_parity(b)) bit_one(); else bit_zero();
}

int diseqc_init(void)
{
    tuner_set_tone22k(0);
    tuner_set_lnb_power(1);
    hal_delay_ms(DISEQC_GAP);
    return 0;
}

int diseqc_send_raw(const uint8_t *bytes, uint32_t len)
{
    if (!bytes || !len) return -1;
    hal_delay_ms(DISEQC_GAP);
    for (uint32_t i = 0; i < len; i++) send_byte(bytes[i]);
    hal_delay_ms(DISEQC_GAP);
    return 0;
}

int diseqc_set_port10(uint8_t port, int tone_off_first)
{
    if (port > 3) return -1;
    uint8_t cmd[3] = { 0xE0, DISEQC_CMD_10_SWITCH, (uint8_t)(0xF0u | (port & 0x03u)) };
    if (tone_off_first) tuner_set_tone22k(0);
    return diseqc_send_raw(cmd, sizeof cmd);
}

int diseqc_set_port11(uint8_t user_band, uint8_t port, int tone_off_first)
{
    if (port > 15 || user_band > 3) return -1;
    uint8_t cmd[3] = { 0xE0, DISEQC_CMD_11_SWITCH, (uint8_t)((user_band << 4) | (port & 0x0Fu)) };
    if (tone_off_first) tuner_set_tone22k(0);
    return diseqc_send_raw(cmd, sizeof cmd);
}

int diseqc_set_tone(uint8_t on) { tuner_set_tone22k(on ? 1 : 0); return 0; }

void diseqc_test_pattern(void)
{
    /* 0xAA, 0x55, 0x00, 0xFF: every bit transition, scope-friendly. */
    static const uint8_t pattern[] = { 0xAAu, 0x55u, 0x00u, 0xFFu };
    diseqc_send_raw(pattern, sizeof pattern);
}
