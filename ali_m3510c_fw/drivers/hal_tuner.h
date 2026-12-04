/* DVB-S/S2 front-end control: LNB power/voltage/tone, PLL tuning, demod lock,
 * signal metering, and the blind-scan stepper.
 *
 * TRUTH LEVEL: the *control flow* (voltage→tone→tune→wait-lock→measure) is the
 * real DVB-S bring-up order and is testable with a scope. The demod register
 * offsets at 0xB8003000 are the project specification's and are NOT measured;
 * treat every write below as a labelled hypothesis (docs/BRINGUP.md §3). */
#ifndef HAL_TUNER_H
#define HAL_TUNER_H

#include <stdint.h>

#define DEMOD_BASE          0xB8003000UL
#define LNB_13V             0u
#define LNB_18V             1u

typedef enum { POL_H = 0, POL_V = 1 } pol_t;

typedef struct {
    uint32_t freq_khz;      /* downlink frequency, kHz                   */
    uint32_t symbol_ksps;   /* symbol rate, ksym/s                       */
    uint8_t  pol;           /* pol_t                                     */
    uint8_t  dvbs2;         /* 0 = DVB-S (QPSK), 1 = DVB-S2 (QPSK/8PSK)  */
    int8_t   lo_sel;        /* 0 = low band LO, 1 = high band (22 kHz)   */
} tp_params_t;

typedef struct {
    int16_t  snr_db_x10;    /* 0.1 dB units                              */
    uint8_t  agc_pct;
    uint8_t  rf_pct;
    uint8_t  locked;
    uint8_t  dvbs2;
    uint8_t  ber_log;       /* exponent only: BER = 10^-n                */
} tuner_status_t;

typedef struct {
    uint32_t lo_khz;        /* scan start, kHz                           */
    uint32_t hi_khz;        /* scan stop, kHz                            */
    uint32_t step_khz;
    uint32_t symbol_ksps;
    uint8_t  pol;
    uint32_t cursor_khz;
} blind_ctx_t;

int  tuner_init(void);
int  tuner_set_lnb_power(uint8_t on);
int  tuner_set_tone22k(uint8_t on);
int  tuner_set_voltage(pol_t pol);
int  tuner_tune(const tp_params_t *tp, uint32_t timeout_ms);
int  tuner_status(tuner_status_t *st);
int  tuner_i2c_write(uint8_t dev, const uint8_t *buf, uint32_t len);

void blind_scan_begin(blind_ctx_t *ctx, uint32_t lo_khz, uint32_t hi_khz,
                      uint32_t step_khz, uint32_t symbol_ksps, uint8_t pol);
int  blind_scan_next(blind_ctx_t *ctx, tp_params_t *found, tuner_status_t *st);
int  blind_scan_progress(const blind_ctx_t *ctx);   /* 0..100 */

#endif /* HAL_TUNER_H */
