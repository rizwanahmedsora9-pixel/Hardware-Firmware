#include "drivers/hal_tuner.h"
#include "drivers/hal_ali3510c.h"
#include "os/osal.h"

/* Demod register map — SPEC-DERIVED PLACEHOLDERS. Every one of these must be
 * confirmed against the vendor SDK or a scope before being trusted. */
#define DEMOD_CTRL          (DEMOD_BASE + 0x00UL)
#define DEMOD_STATUS        (DEMOD_BASE + 0x04UL)   /* bit0 = signal lock       */
#define DEMOD_NCO           (DEMOD_BASE + 0x08UL)   /* IF frequency word        */
#define DEMOD_SYMRATE       (DEMOD_BASE + 0x0CUL)
#define DEMOD_SNR           (DEMOD_BASE + 0x10UL)   /* 0.1 dB, 8 bit            */
#define DEMOD_AGC           (DEMOD_BASE + 0x14UL)   /* 0..255                   */
#define DEMOD_BER           (DEMOD_BASE + 0x18UL)
#define DEMOD_LNB           (DEMOD_BASE + 0x1CUL)   /* bit0 power, bit1 volt, bit2 tone */
#define DEMOD_I2C           (DEMOD_BASE + 0x20UL)

#define DEMOD_STATUS_LOCK   0x00000001u
#define DEMOD_STATUS_DVBS2  0x00000002u

#define IF_CENTER_KHZ       1250000u     /* 1250 MHz IF for C/Ku band          */
#define LNB_POWER_ON        0x01u
#define LNB_TONE_ON         0x04u
#define LNB_VOLT_18V        0x02u

static uint8_t s_tone, s_power, s_volt;

static uint32_t nco_word(uint32_t if_khz)
{
    /* 32-bit NCO on a 36 MHz reference: word = f_IF / f_ref * 2^32. */
    uint64_t num = (uint64_t)if_khz * 1000ull;
    uint64_t den = 36000000ull;
    return (uint32_t)((num << 32) / den);
}

static void lnb_latch(void)
{
    uint32_t v = 0;
    if (s_power) v |= LNB_POWER_ON;
    if (s_tone)  v |= LNB_TONE_ON;
    if (s_volt)  v |= LNB_VOLT_18V;
    REG32(DEMOD_LNB) = v;
}

int tuner_init(void)
{
    s_tone = s_power = s_volt = 0;
    REG32(DEMOD_CTRL) = 0;
    lnb_latch();
    return 0;
}

int tuner_set_lnb_power(uint8_t on) { s_power = on ? 1u : 0u; lnb_latch(); return 0; }
int tuner_set_tone22k(uint8_t on)   { s_tone  = on ? 1u : 0u; lnb_latch(); return 0; }

int tuner_set_voltage(pol_t pol)
{
    s_volt = (pol == POL_V) ? 1u : 0u;
    lnb_latch();
    hal_delay_ms(10);                 /* LNB supply settling */
    return 0;
}

int tuner_tune(const tp_params_t *tp, uint32_t timeout_ms)
{
    if (!tp || tp->freq_khz == 0 || tp->symbol_ksps == 0) return -1;

    tuner_set_lnb_power(1);
    tuner_set_voltage((pol_t)tp->pol);
    tuner_set_tone22k(tp->lo_sel ? 1 : 0);      /* band selection is the 22 kHz tone */
    hal_delay_ms(20);

    uint32_t if_khz = (tp->freq_khz > IF_CENTER_KHZ) ? (tp->freq_khz - IF_CENTER_KHZ)
                                                     : (IF_CENTER_KHZ - tp->freq_khz);
    REG32(DEMOD_NCO) = nco_word(if_khz);
    REG32(DEMOD_SYMRATE) = tp->symbol_ksps;   /* the block takes ksym/s as an integer */
    REG32(DEMOD_CTRL) = tp->dvbs2 ? 0x02u : 0x01u;            /* modulation select */

    uint32_t t0 = hal_millis();
    while ((hal_millis() - t0) < timeout_ms) {
        if (REG32(DEMOD_STATUS) & DEMOD_STATUS_LOCK) return 0;
        hal_delay_ms(5);
    }
    return -2;                                   /* no lock within timeout */
}

int tuner_status(tuner_status_t *st)
{
    if (!st) return -1;
    uint32_t s = REG32(DEMOD_STATUS);
    memset(st, 0, sizeof *st);
    st->locked  = (uint8_t)((s & DEMOD_STATUS_LOCK) ? 1 : 0);
    st->dvbs2   = (uint8_t)((s & DEMOD_STATUS_DVBS2) ? 1 : 0);
    st->snr_db_x10 = (int16_t)(REG32(DEMOD_SNR) & 0xFFu);
    st->agc_pct = (uint8_t)((REG32(DEMOD_AGC) & 0xFFu) * 100u / 255u);
    st->rf_pct  = st->agc_pct;
    st->ber_log = (uint8_t)(REG32(DEMOD_BER) & 0x0Fu);
    return 0;
}

int tuner_i2c_write(uint8_t dev, const uint8_t *buf, uint32_t len)
{
    if (!buf || len > 8) return -1;
    uint32_t word = (uint32_t)dev << 24;
    for (uint32_t i = 0; i < len; i++) word |= (uint32_t)buf[i] << (16 - 8 * i);
    REG32(DEMOD_I2C) = word;
    return 0;
}

void blind_scan_begin(blind_ctx_t *ctx, uint32_t lo_khz, uint32_t hi_khz,
                      uint32_t step_khz, uint32_t symbol_ksps, uint8_t pol)
{
    if (!ctx) return;
    ctx->lo_khz = lo_khz;
    ctx->hi_khz = hi_khz;
    ctx->step_khz = step_khz ? step_khz : 2000u;
    ctx->symbol_ksps = symbol_ksps ? symbol_ksps : 27500u;
    ctx->pol = pol;
    ctx->cursor_khz = lo_khz;
}

int blind_scan_next(blind_ctx_t *ctx, tp_params_t *found, tuner_status_t *st)
{
    if (!ctx || !found) return -1;
    while (ctx->cursor_khz <= ctx->hi_khz) {
        tp_params_t tp = {
            .freq_khz = ctx->cursor_khz,
            .symbol_ksps = ctx->symbol_ksps,
            .pol = ctx->pol,
            .dvbs2 = 1,
            .lo_sel = 0,
        };
        ctx->cursor_khz += ctx->step_khz;
        if (tuner_tune(&tp, 120) == 0) {
            *found = tp;
            if (st) tuner_status(st);
            return 1;                    /* locked */
        }
    }
    return 0;                            /* scan finished */
}

int blind_scan_progress(const blind_ctx_t *ctx)
{
    if (!ctx || ctx->hi_khz <= ctx->lo_khz) return 100;
    uint32_t done = ctx->cursor_khz - ctx->lo_khz;
    uint32_t span = ctx->hi_khz - ctx->lo_khz;
    if (done > span) done = span;
    return (int)(done * 100u / span);
}
