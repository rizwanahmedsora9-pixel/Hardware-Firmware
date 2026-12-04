#include "app/sat_tp_scan.h"
#include "app/si_parser.h"
#include "drivers/hal_tuner.h"
#include "drivers/hal_demux.h"
#include "drivers/hal_ali3510c.h"
#include "os/libc_min.h"

/* Long enough for a slow multiplex, short enough that a dead transponder does
 * not hold the CPU for seconds. This wait is the longest blocking moment in the
 * firmware; the IR task cannot sample keys during it. */
#define SI_TIMEOUT_MS        1500u
#define SCAN_LO_KHZ          3400000u    /* C-band 3.4 GHz ... */
#define SCAN_HI_KHZ          4200000u    /* ... 4.2 GHz, 2 MHz steps    */
#define SCAN_STEP_KHZ        2000u
#define SCAN_DEFAULT_SR      27500u

static void to_tp(const scan_ctx_t *ctx, tp_params_t *tp, uint32_t freq_khz, uint32_t sr)
{
    const sat_record_t *sat = &g_db.sats[ctx->sat_idx];
    tp->freq_khz = freq_khz;
    tp->symbol_ksps = sr;
    tp->pol = ctx->pol;
    tp->dvbs2 = ctx->dvbs2;
    /* Band selection: on a Ku satellite with two LOs the 22 kHz tone selects the
     * high band, whose band edge is the conventional 11.7 GHz. C-band satellites
     * carry a single LO and never need the tone. */
    tp->lo_sel = (sat->lo_high_mhz && sat->lo_high_mhz != sat->lo_low_mhz &&
                  freq_khz >= 11700000u) ? 1 : 0;
}

static void store_programs(scan_ctx_t *ctx, uint8_t tp_idx)
{
    for (int i = 0; i < g_si.count; i++) {
        const si_program_t *p = &g_si.prog[i];
        if (!p->has_video && !p->has_audio) continue;
        if (ctx->fta_only && p->scrambled) { ctx->skipped_scrambled++; continue; }

        channel_record_t ch;
        memset(&ch, 0, sizeof ch);
        if (p->name[0]) {
            size_t n = strlen(p->name);
            if (n >= CH_NAME_LEN) n = CH_NAME_LEN - 1;
            memcpy(ch.name, p->name, n);
        } else {
            snprintf(ch.name, sizeof ch.name, "CH %u", (unsigned)p->program_number);
        }
        ch.tp_idx = tp_idx;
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
    ctx->pol = 0;
    ctx->symbol_ksps = SCAN_DEFAULT_SR;
    ctx->last_error = 0;

    if (ctx->blind) {
        ctx->lo_khz = SCAN_LO_KHZ;
        ctx->hi_khz = SCAN_HI_KHZ;
        ctx->step_khz = SCAN_STEP_KHZ;
        ctx->cursor_khz = ctx->lo_khz;
        ctx->manual_idx = 0;
    } else {
        /* Manual mode walks the satellite's stored transponders. With none
         * stored there is nothing to do, and saying so beats scanning nothing. */
        uint16_t first = 0xFFFF;
        for (uint16_t i = 0; i < g_db.num_tps; i++)
            if (g_db.tps[i].sat_idx == sat_idx) { first = i; break; }
        if (first == 0xFFFF) {
            hal_printf("[scan] no transponders stored for %s\n", g_db.sats[sat_idx].name);
            ctx->state = SCAN_DONE;
            return 1;
        }
        ctx->manual_idx = first;
    }

    ctx->state = SCAN_TUNE;
    hal_printf("[scan] %s %s on %s\n",
               ctx->blind ? "blind" : "manual",
               ctx->fta_only ? "(FTA+)" : "", g_db.sats[sat_idx].name);
    return 0;
}

void scan_abort(scan_ctx_t *ctx)
{
    if (!ctx) return;
    ctx->state = SCAN_ABORTED;
    si_end();
    demux_close_all();
}

/* Advance one transponder. Returns 1 when the whole scan is finished. */
static int do_one_tp(scan_ctx_t *ctx, uint32_t freq_khz, uint32_t sr)
{
    tp_params_t tp;
    to_tp(ctx, &tp, freq_khz, sr);

    ctx->state = SCAN_TUNE;
    if (tuner_tune(&tp, 400) != 0) {
        hal_printf("[scan] %u.%03u MHz: no lock\n", freq_khz / 1000u, freq_khz % 1000u);
        return 0;
    }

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
    if (tp_idx >= 0) store_programs(ctx, (uint8_t)tp_idx);

    ctx->state = SCAN_STORE;
    si_dump();                    /* per-TP listing keeps bring-up notes in one log */
    si_end();
    demux_close_all();
    return 0;
}

int scan_step(scan_ctx_t *ctx)
{
    if (!ctx) return -1;
    if (ctx->state == SCAN_DONE || ctx->state == SCAN_ABORTED) return 1;

    if (ctx->blind) {
        if (ctx->cursor_khz > ctx->hi_khz) {
            ctx->state = SCAN_DONE;
            ctx->progress = 100;
            g_db.last_channel = 0;
            db_sort_channels();
            return 1;
        }
        uint32_t f = ctx->cursor_khz;
        ctx->cursor_khz += ctx->step_khz;
        ctx->progress = (int)(((f - ctx->lo_khz) * 100u) /
                              ((ctx->hi_khz - ctx->lo_khz) + 1u));
        do_one_tp(ctx, f, ctx->symbol_ksps);
        return 0;
    }

    /* manual: next stored transponder of this satellite */
    uint16_t n = g_db.num_tps;
    while (ctx->manual_idx < n && g_db.tps[ctx->manual_idx].sat_idx != ctx->sat_idx)
        ctx->manual_idx++;
    if (ctx->manual_idx >= n) {
        ctx->state = SCAN_DONE;
        ctx->progress = 100;
        g_db.last_channel = (g_db.num_channels > 0) ? 0 : 0xFFFF;
        db_sort_channels();
        return 1;
    }

    const tp_record_t *t = &g_db.tps[ctx->manual_idx];
    uint32_t f = (uint32_t)t->freq_mhz * 1000u;
    uint32_t sr = t->sym_ksps ? t->sym_ksps : SCAN_DEFAULT_SR;
    ctx->pol = t->pol;
    ctx->dvbs2 = t->dvbs2;
    ctx->manual_idx++;
    ctx->progress = (int)((uint32_t)ctx->manual_idx * 100u / (n ? n : 1u));
    do_one_tp(ctx, f, sr);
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
