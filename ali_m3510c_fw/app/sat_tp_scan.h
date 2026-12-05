/* Transponder/channel scan state machine.
 *
 * scan_step() is called from the main loop and returns after at most one
 * transponder, so the OSD keeps updating and the IR remote stays responsive
 * during a scan — a blocking scan loop is the classic reason a receiver "hangs"
 * while searching.
 *
 * Two modes: manual (walk the transponders already stored for the satellite) and
 * blind (sweep the band in steps and keep whatever locks).
 */
#ifndef SAT_TP_SCAN_H
#define SAT_TP_SCAN_H

#include <stdint.h>
#include "app/flash_db.h"

typedef enum {
    SCAN_IDLE = 0,
    SCAN_TUNE,
    SCAN_SI,
    SCAN_STORE,
    SCAN_DONE,
    SCAN_ABORTED,
} scan_state_t;

typedef struct {
    scan_state_t state;
    uint8_t  sat_idx;
    uint8_t  blind;
    uint8_t  fta_only;
    uint8_t  dvbs2;
    uint8_t  pol;
    uint32_t cursor_khz;
    uint32_t lo_khz;
    uint32_t hi_khz;
    uint32_t step_khz;
    uint32_t symbol_ksps;
    uint16_t manual_idx;        /* transponder being walked in manual mode */
    uint16_t manual_total;      /* stored TPs of this satellite (progress base) */
    uint16_t found_tps;
    uint16_t found_channels;
    uint16_t skipped_scrambled;
    uint16_t total_steps;       /* blind: (freq steps) x bands x polarizations */
    uint16_t done_steps;
    uint8_t  band_idx;          /* 0 = low/single band, 1 = universal Ku high   */
    uint8_t  num_bands;
    uint8_t  pol_sweep;         /* 1 = scan H then V (default)                  */
    uint8_t  reserved;
    int      progress;          /* 0..100 */
    int32_t  last_error;
} scan_ctx_t;

int  scan_begin(scan_ctx_t *ctx, uint8_t sat_idx, int blind, int fta_only);
/* Optional blind-scan tuning before the first scan_step(): symbol rate in
 * ksps, pol_mode 0 = H+V, 1 = H only, 2 = V only. Recomputes step & total. */
void scan_configure(scan_ctx_t *ctx, uint32_t symbol_ksps, int pol_mode);
int  scan_step(scan_ctx_t *ctx);          /* 0 running, 1 done, -1 fatal */
void scan_abort(scan_ctx_t *ctx);
void scan_report(const scan_ctx_t *ctx);  /* one console line per TP, bring-up aid */

#endif /* SAT_TP_SCAN_H */
