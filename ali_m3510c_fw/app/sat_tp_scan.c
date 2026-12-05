#include "app/sat_tp_scan.h"
#include "app/si_parser.h"
#include "drivers/hal_tuner.h"
#include "drivers/hal_diseqc.h"
#include "drivers/hal_demux.h"
#include "drivers/hal_ali3510c.h"
#include "os/libc_min.h"

/* Long enough for a slow multiplex, short enough that a dead transponder does
 * not hold the CPU for seconds. This wait is the longest blocking moment in the
 * firmware; the IR task cannot sample keys during it. */
#define SI_TIMEOUT_MS        1500u
#define SCAN_DEFAULT_SR      27500u

/* L-band tuner input window 950..2150 MHz (universal DVB-S/S2 LNB standard).
 * Downlink limits are derived from the satellite's LNB LO instead of assuming
 * every dish is C-band (an earlier version swept 3.4..4.2 GHz even on Ku). */
#define IF_MIN_KHZ           950000u
#define IF_MAX_KHZ           2150000u
#define CBAND_LO_KHZ         3400000u
#define CBAND_HI_KHZ         4200000u
#define KU_BAND_SPLIT_KHZ    11700000u

typedef struct {
    uint32_t lo_khz;
    uint32_t hi_khz;
    uint8_t  lo_sel;
} band_span_t;

/* Determine the downlink spans to sweep for the satellite's configured LOs. */
static uint8_t sat_bands(uint8_t sat_idx, band_span_t out[2])
{
    const sat_record_t *s = &g_db.sats[sat_idx];
    uint32_t lo_low = (uint32_t)s->lo_low_mhz * 1000u;
    uint32_t lo_high = (uint32_t)s->lo_high_mhz * 1000u;

    if (lo_low == 0u) lo_low = 5150000u;
    if (lo_high == 0u) lo_high = lo_low;

    /* C-band (LO ~5.15 GHz): high-side injection IF = LO - RF. Standard C-band
     * receive allocation 3.4..4.2 GHz maps to 950..1750 MHz IF. */
    if (lo_low < 8000000u) {
        out[0].lo_khz = CBAND_LO_KHZ;
        out[0].hi_khz = CBAND_HI_KHZ;
        out[0].lo_sel = 0;
        return 1;
    }

    /* Universal Ku (two distinct LOs, e.g. 9.75 / 10.60 GHz): low band selected
     * with 22 kHz off below 11.7 GHz, high band with 22 kHz on above it. */
    if (lo_high != lo_low && lo_high > lo_low) {
        out[0].lo_khz = lo_low + IF_MIN_KHZ;         /* 10.700 GHz */
        out[0].hi_khz = KU_BAND_SPLIT_KHZ - 1000u;   /* 11.699 GHz */
        out[0].lo_sel = 0;
        out[1].lo_khz = KU_BAND_SPLIT_KHZ;           /* 11.700 GHz */
        out[1].hi_khz = lo_high + IF_MAX_KHZ;        /* 12.750 GHz */
        out[1].lo_sel = 1;
        if (out[0].hi_khz > lo_low + IF_MAX_KHZ) out[0].hi_khz = lo_low + IF_MAX_KHZ;
        if (out[1].hi_khz < out[1].lo_khz) out[1].hi_khz = out[1].lo_khz;
        return 2;
    }

    /* Single-LO Ku (e.g. 10.75 / 11.30 GHz): sweep its 950..2150 MHz IF span. */
    out[0].lo_khz = lo_low + IF_MIN_KHZ;
    out[0].hi_khz = lo_low + IF_MAX_KHZ;
    out[0].lo_sel = 0;
    return 1;
}

static void to_tp(const scan_ctx_t *ctx, tp_params_t *tp, uint32_t freq_khz,
                  uint32_t sr, uint8_t lo_sel)
{
    tp->freq_khz = freq_khz;
    tp->symbol_ksps = sr;
    tp->pol = ctx->pol;
    tp->dvbs2 = ctx->dvbs2;
    tp->lo_sel = (int8_t)lo_sel;
}

static void store_programs(scan_ctx_t *ctx, tp_record_t *tp_rec)
{
    /* Locate the just-stored TP by identity: TP arrays are compacted on delete,
     * and channel_record_t.tp_idx is 16-bit, so never truncate an int index. */
    int tp_idx = (int)(tp_rec - g_db.tps);
    if (tp_idx < 0 || tp_idx >= g_db.num_tps) return;

    for (int i = 0; i < g_si.count; i++) {
        const si_program_t *p = &g_si.prog[i];
        if (!p->has_video && !p->has_audio) continue;
        if (ctx->fta_only && p->scrambled) { ctx->skipped_scrambled++; continue; }

        channel_record_t ch;
        memset(&ch, 0, sizeof ch);
        if (p->name[0]) {
            size_t n = strnlen(p->name, SI_SERVICE_NAME);
            if (n >= CH_NAME_LEN) n = CH_NAME_LEN - 1;
            memcpy(ch.name, p->name, n);
        } else {
            snprintf(ch.name, sizeof ch.name, "CH %u", (unsigned)p->program_number);
        }
        ch.tp_idx = (uint16_t)tp_idx;
        ch.service_id = p->program_number;
        ch.video_pid = p->video_pid;
        ch.audio_pid = p->audio_pid;
        ch.pcr_pid = p->pcr_pid;
        ch.video_type = p->video_type;
        ch.audio_type = p->audio_type;
        if (p->scrambled) ch.flags |= CH_FLAG_SCRAMBLED;
        if (p->service_type == 0x02 || (!p->has_video && p->has_audio))
            ch.flags |= CH_FLAG_RADIO;

        if (db_add_channel(&ch) >= 0) ctx->found_channels++;
    }
}

int scan_begin(scan_ctx_t *ctx, uint8_t sat_idx, int blind, int fta_only)
{
    if (!ctx) return -1;
    if (sat_idx >= g_db.num_sats) return -2;

    memset(ctx, 0, sizeof *ctx);
    ctx->sat_idx = sat_idx;
    ctx->blind = blind ? 1 : 0;
    ctx->fta_only = fta_only ? 1 : 0;
    ctx->dvbs2 = 1;
    ctx->pol = POL_H;
    ctx->pol_sweep = 1;
    ctx->symbol_ksps = SCAN_DEFAULT_SR;
    ctx->last_error = 0;

    /* Select the satellite's physical switch port before touching the tuner. */
    const sat_record_t *sat = &g_db.sats[sat_idx];
    char sat_name[SAT_NAME_LEN + 1];
    memcpy(sat_name, sat->name, SAT_NAME_LEN);
    sat_name[SAT_NAME_LEN] = '\0';
    (void)diseqc_set_port10(sat->diseqc_port, 1);
    g_db.active_sat = sat_idx;

    if (ctx->blind) {
        band_span_t spans[2];
        ctx->num_bands = sat_bands(sat_idx, spans);
        ctx->band_idx = 0;
        ctx->lo_khz = spans[0].lo_khz;
        ctx->hi_khz = spans[0].hi_khz;
        /* Frequency step <= ~40% of symbol rate (2/5 * SR) so a QPSK carrier
         * (occupied BW ~ 1.35 * SR) cannot fall between two probe frequencies.
         * For 27.5 Msym/s this is 11 MHz — ~10x faster than a 2 MHz grid while
         * still catching narrow (~4 Msym/s -> clamped 4 MHz) feeds. */
        uint32_t sr_hz = ctx->symbol_ksps * 1000u;
        ctx->step_khz = (sr_hz * 2u / 5u) / 1000u;
        if (ctx->step_khz < 4000u) ctx->step_khz = 4000u;
        if (ctx->step_khz > 20000u) ctx->step_khz = 20000u;
        ctx->cursor_khz = ctx->lo_khz;

        uint32_t total = 0;
        for (uint8_t b = 0; b < ctx->num_bands; b++) {
            uint32_t span = spans[b].hi_khz - spans[b].lo_khz;
            total += (span / ctx->step_khz) + 1u;
        }
        if (ctx->pol_sweep) total *= 2u;
        ctx->total_steps = (uint16_t)(total > 0xFFFFu ? 0xFFFFu : total);
        ctx->done_steps = 0;
        ctx->manual_idx = 0;
    } else {
        /* Manual mode walks only the transponders stored for this satellite. */
        uint16_t first = 0xFFFF, count = 0;
        for (uint16_t i = 0; i < g_db.num_tps; i++) {
            if (g_db.tps[i].sat_idx != sat_idx) continue;
            if (first == 0xFFFF) first = i;
            count++;
        }
        ctx->manual_total = count;
        if (first == 0xFFFF) {
            hal_printf("[scan] no transponders stored for %s\n", sat_name);
            ctx->state = SCAN_DONE;
            return 1;
        }
        ctx->manual_idx = first;
    }

    ctx->state = SCAN_TUNE;
    hal_printf("[scan] %s %s on %s (%u steps/tps)\n",
               ctx->blind ? "blind" : "tp-list",
               ctx->fta_only ? "FTA-only" : "all", sat_name,
               (unsigned)(ctx->blind ? ctx->total_steps : ctx->manual_total));
    return 0;
}

void scan_configure(scan_ctx_t *ctx, uint32_t symbol_ksps, int pol_mode)
{
    if (!ctx || !ctx->blind || ctx->state == SCAN_DONE || ctx->state == SCAN_ABORTED) return;
    if (symbol_ksps >= 1000u && symbol_ksps <= 45000u) ctx->symbol_ksps = symbol_ksps;

    uint32_t sr_hz = ctx->symbol_ksps * 1000u;
    ctx->step_khz = (sr_hz * 2u / 5u) / 1000u;
    if (ctx->step_khz < 4000u) ctx->step_khz = 4000u;
    if (ctx->step_khz > 20000u) ctx->step_khz = 20000u;

    ctx->pol_sweep = (pol_mode == 0) ? 1u : 0u;
    ctx->pol = (pol_mode == 2) ? POL_V : POL_H;
    ctx->band_idx = 0;

    band_span_t spans[2];
    ctx->num_bands = sat_bands(ctx->sat_idx, spans);
    ctx->lo_khz = spans[0].lo_khz;
    ctx->hi_khz = spans[0].hi_khz;
    ctx->cursor_khz = ctx->lo_khz;

    uint32_t total = 0;
    for (uint8_t b = 0; b < ctx->num_bands; b++)
        total += ((spans[b].hi_khz - spans[b].lo_khz) / ctx->step_khz) + 1u;
    if (ctx->pol_sweep) total *= 2u;
    ctx->total_steps = (uint16_t)(total > 0xFFFFu ? 0xFFFFu : total);
}

void scan_abort(scan_ctx_t *ctx)
{
    if (!ctx) return;
    ctx->state = SCAN_ABORTED;
    si_end();
    demux_close_all();
}

/* Advance one transponder. Returns 1 when the whole scan is finished. */
static int do_one_tp(scan_ctx_t *ctx, uint32_t freq_khz, uint32_t sr, uint8_t lo_sel)
{
    tp_params_t tp;
    to_tp(ctx, &tp, freq_khz, sr, lo_sel);

    ctx->state = SCAN_TUNE;
    if (tuner_tune(&tp, 400) != 0) return 0;

    ctx->state = SCAN_SI;
    si_begin();
    int r = si_collect(SI_TIMEOUT_MS);
    if (r < 0) {
        hal_printf("[scan] %u MHz: locked, no PAT\n", (unsigned)(freq_khz / 1000u));
        si_end();
        return 0;
    }

    int tp_idx = db_find_tp(ctx->sat_idx, (uint16_t)(freq_khz / 1000u), ctx->pol);
    if (tp_idx < 0) {
        tp_idx = db_add_tp(ctx->sat_idx, (uint16_t)(freq_khz / 1000u),
                           (uint16_t)sr, ctx->pol, ctx->dvbs2);
        if (tp_idx >= 0) ctx->found_tps++;
    }
    if (tp_idx >= 0 && tp_idx < g_db.num_tps) store_programs(ctx, &g_db.tps[tp_idx]);

    ctx->state = SCAN_STORE;
    si_dump();                    /* per-TP listing keeps bring-up notes in one log */
    si_end();
    demux_close_all();
    return 0;
}

static int finish(scan_ctx_t *ctx)
{
    ctx->state = SCAN_DONE;
    ctx->progress = 100;
    g_db.last_channel = 0;
    db_sort_channels();
    return 1;
}

int scan_step(scan_ctx_t *ctx)
{
    if (!ctx) return -1;
    if (ctx->state == SCAN_DONE || ctx->state == SCAN_ABORTED) return 1;

    if (ctx->blind) {
        band_span_t spans[2];
        (void)sat_bands(ctx->sat_idx, spans);
        if (ctx->cursor_khz > ctx->hi_khz) {
            /* Exhausted this (polarization, band): advance band, then pol. */
            if (ctx->band_idx + 1u < ctx->num_bands) {
                ctx->band_idx++;
            } else if (ctx->pol_sweep && ctx->pol == POL_H) {
                ctx->band_idx = 0;
                ctx->pol = POL_V;
            } else {
                return finish(ctx);
            }
            ctx->lo_khz = spans[ctx->band_idx].lo_khz;
            ctx->hi_khz = spans[ctx->band_idx].hi_khz;
            ctx->cursor_khz = ctx->lo_khz;
        }
        uint32_t f = ctx->cursor_khz;
        ctx->cursor_khz += ctx->step_khz;
        if (ctx->done_steps < 0xFFFFu) ctx->done_steps++;
        if (ctx->total_steps)
            ctx->progress = (int)((uint32_t)ctx->done_steps * 100u / ctx->total_steps);
        do_one_tp(ctx, f, ctx->symbol_ksps, spans[ctx->band_idx].lo_sel);
        return 0;
    }

    /* manual: next stored transponder of this satellite */
    uint16_t n = g_db.num_tps;
    while (ctx->manual_idx < n && g_db.tps[ctx->manual_idx].sat_idx != ctx->sat_idx)
        ctx->manual_idx++;
    if (ctx->manual_idx >= n) return finish(ctx);

    const tp_record_t t = g_db.tps[ctx->manual_idx];   /* copy: do_one_tp may append */
    uint32_t f = (uint32_t)t.freq_mhz * 1000u;
    uint32_t sr = t.sym_ksps ? t.sym_ksps : SCAN_DEFAULT_SR;
    ctx->pol = t.pol;
    ctx->dvbs2 = t.dvbs2;
    ctx->manual_idx++;

    const sat_record_t *sat = &g_db.sats[ctx->sat_idx];
    uint8_t lo_sel = (sat->lo_high_mhz > sat->lo_low_mhz &&
                      sat->lo_low_mhz >= 8000u && t.freq_mhz >= 11700u) ? 1u : 0u;

    /* Count how many of this satellite's TPs are at or before manual_idx. */
    uint16_t seen = 0;
    for (uint16_t i = 0; i < ctx->manual_idx && i < g_db.num_tps; i++)
        if (g_db.tps[i].sat_idx == ctx->sat_idx) seen++;
    ctx->progress = ctx->manual_total
                  ? (int)((uint32_t)seen * 100u / ctx->manual_total) : 100;

    do_one_tp(ctx, f, sr, lo_sel);
    return (ctx->state == SCAN_ABORTED) ? 1 : 0;
}

void scan_report(const scan_ctx_t *ctx)
{
    if (!ctx) return;
    hal_printf("[scan] %d%%  %u MHz  tps %u  channels %u  skipped %u\n",
               ctx->progress, (unsigned)(ctx->cursor_khz / 1000u),
               (unsigned)ctx->found_tps, (unsigned)ctx->found_channels,
               (unsigned)ctx->skipped_scrambled);
}
