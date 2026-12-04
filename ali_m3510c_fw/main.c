/* ALi M3510C DVB-S2 receiver — application entry point.
 *
 * Boot order matters: console first (so a crash is visible), then flash and the
 * database (a corrupt database must not stop the box from starting), then the
 * display, then the tuner. Every optional block is allowed to fail: a unit with
 * no Wi-Fi adapter or a dead encoder still boots to a usable menu.
 *
 * After init the box runs six cooperative tasks through osal. Nothing blocks for
 * longer than a transponder lock attempt, so the remote stays responsive and the
 * OSD keeps redrawing during a scan.
 */
#include <stdint.h>
#include <stddef.h>

#include "drivers/hal_ali3510c.h"
#include "drivers/hal_flash.h"
#include "drivers/hal_osd.h"
#include "drivers/hal_tuner.h"
#include "drivers/hal_diseqc.h"
#include "drivers/hal_demux.h"
#include "drivers/hal_av_dec.h"
#include "drivers/driver_ir.h"
#include "drivers/driver_ch455.h"

#include "app/flash_db.h"
#include "app/si_parser.h"
#include "app/sat_tp_scan.h"
#include "app/fta_filter.h"
#include "app/channel_editor.h"
#include "app/epg_eit.h"
#include "app/parental_lock.h"
#include "app/usb_db_backup.h"
#include "app/usb_ota_upgrade.h"
#include "app/wifi_setup_ui.h"

#include "net/net_lwip_glue.h"
#include "net/sat2ip_server.h"

#include "os/libc_min.h"
#include "os/osal.h"

#define FW_VERSION          "1.0.0"

/* Build date comes from the build system, not __DATE__: a reproducible build must
 * not change when the clock does, and clang rejects __DATE__ under -Werror with
 * -Wdate-time. `make` passes -DFW_BUILD_DATE="\"YYYY-MM-DD\"" (see Makefile). */
#ifndef FW_BUILD_DATE
#define FW_BUILD_DATE       "unspecified"
#endif

/* --- application state --------------------------------------------------- */

typedef enum { SCREEN_TV = 0, SCREEN_MENU, SCREEN_LIST, SCREEN_SCAN, SCREEN_WIFI, SCREEN_INFO } screen_t;

static screen_t      s_screen = SCREEN_TV;
static int           s_cur_ch = -1;
static uint8_t       s_volume = 60;
static uint8_t       s_muted;
static fta_filter_t  s_filter;
static scan_ctx_t    s_scan;
static int           s_scan_running;
static uint32_t      s_banner_until;
static uint8_t       s_post_fail;

/* TS tap for SAT>IP: 7 packets make one standard RTP payload. */
static uint8_t  s_tap_buf[SAT2IP_RTP_PAYLOAD];
static uint32_t s_tap_fill;

/* --- helpers ------------------------------------------------------------- */

static const char *ch_name(int idx)
{
    if (idx < 0 || idx >= (int)g_db.num_channels) return "(no channel)";
    return g_db.channels[idx].name[0] ? g_db.channels[idx].name : "?";
}

static void banner(const char *line, uint32_t hold_ms)
{
    osd_banner(FW_VERSION " — ALi M3510C", line, hold_ms);
    s_banner_until = hal_millis() + hold_ms;
}

static void draw_tv(void)
{
    if (s_screen != SCREEN_TV) return;
    if ((int32_t)(hal_millis() - s_banner_until) < 0) return;   /* banner owns the screen */
    osd_clear(COLOR_TRANSPARENT);
    (void)ch_name;
}

static void draw_status_line(void)
{
    avdec_status_t av;
    avdec_status(&av);
    tuner_status_t ts;
    tuner_status(&ts);
    osd_fill_rect(0, 0, OSD_W, 22, COLOR_DARKBLUE);
    osd_textf(1, 0, COLOR_WHITE, COLOR_DARKBLUE, "CH %d  %s", s_cur_ch + 1, ch_name(s_cur_ch));
    osd_textf(40, 0, ts.locked ? COLOR_GREEN : COLOR_RED, COLOR_DARKBLUE,
              "%s %d.%d dB", ts.locked ? "LOCK" : "NOLOCK",
              ts.snr_db_x10 / 10, ts.snr_db_x10 % 10);
    osd_textf(64, 0, s_muted ? COLOR_RED : COLOR_WHITE, COLOR_DARKBLUE,
              "VOL %u%%%s", (unsigned)s_volume, s_muted ? " MUTE" : "");
    osd_commit();
    (void)av;
}

/* --- zapping ------------------------------------------------------------ */

static void ts_tap_reset(void) { s_tap_fill = 0; }

static void ts_tap_cb(uint16_t pid, const uint8_t *pkt, void *ctx)
{
    (void)pid; (void)ctx;
    if (!pkt) return;
    memcpy(s_tap_buf + s_tap_fill, pkt, TS_PACKET_SIZE);
    s_tap_fill += TS_PACKET_SIZE;
    if (s_tap_fill >= SAT2IP_RTP_PAYLOAD) {
        sat2ip_feed_ts(s_tap_buf, SAT2IP_TS_PER_PACKET);
        s_tap_fill = 0;
    }
}

static int tune_channel(int idx, int user_initiated)
{
    if (idx < 0 || idx >= (int)g_db.num_channels) return -1;
    const channel_record_t *ch = &g_db.channels[idx];
    if (pl_channel_locked(idx) && !pl_session_unlocked(idx) && user_initiated) {
        banner("Channel locked — enter PIN", 2000);
        return -2;
    }
    if (ch->tp_idx >= g_db.num_tps) return -3;

    const tp_record_t *tp = &g_db.tps[ch->tp_idx];
    const sat_record_t *sat = &g_db.sats[tp->sat_idx];

    diseqc_set_port10(sat->diseqc_port, 1);
    tp_params_t p = {
        .freq_khz = (uint32_t)tp->freq_mhz * 1000u,
        .symbol_ksps = tp->sym_ksps,
        .pol = tp->pol,
        .dvbs2 = tp->dvbs2,
        .lo_sel = (sat->lo_high_mhz != sat->lo_low_mhz && tp->freq_mhz >= 11700u) ? 1 : 0,
    };
    if (tuner_tune(&p, 500) != 0) {
        banner("No signal on this transponder", 1500);
        return -4;
    }

    demux_close_all();
    ts_tap_reset();
    if (sat2ip_client_count() > 0 && ch->video_pid != 0x1FFF)
        demux_open(ch->video_pid, ts_tap_cb, 0, 0);

    avdec_start(ch->video_pid, ch->audio_pid, ch->pcr_pid, ch->video_type, ch->audio_type);
    epg_begin();                                  /* EIT lives on the same mux */

    s_cur_ch = idx;
    g_db.last_channel = (uint16_t)idx;
    if (user_initiated) draw_status_line();
    return 0;
}

static void zap(int dir)
{
    int next = fta_next(&s_filter, s_cur_ch, dir);
    if (next >= 0) tune_channel(next, 1);
}

/* --- menus -------------------------------------------------------------- */

static void menu_draw(void)
{
    osd_clear(COLOR_TRANSPARENT);
    osd_panel(2, 2, 60, 22, COLOR_CYAN);
    osd_text(4, 2, "Main menu", COLOR_WHITE, COLOR_DARKBLUE);
    osd_text(4, 4,  "1  Scan satellites", COLOR_WHITE, COLOR_DARKBLUE);
    osd_text(4, 5,  "2  Channel list", COLOR_WHITE, COLOR_DARKBLUE);
    osd_text(4, 6,  "3  Channel editor", COLOR_WHITE, COLOR_DARKBLUE);
    osd_text(4, 7,  "4  EPG", COLOR_WHITE, COLOR_DARKBLUE);
    osd_text(4, 8,  "5  Wireless setup", COLOR_WHITE, COLOR_DARKBLUE);
    osd_text(4, 9,  "6  USB backup / restore", COLOR_WHITE, COLOR_DARKBLUE);
    osd_text(4, 10, "7  System information", COLOR_WHITE, COLOR_DARKBLUE);
    osd_text(4, 11, "8  Parental lock", COLOR_WHITE, COLOR_DARKBLUE);
    osd_text(4, 18, "EXIT returns to TV", COLOR_GREY, COLOR_DARKBLUE);
    osd_commit();
}

static void channel_list_draw(void)
{
    osd_clear(COLOR_TRANSPARENT);
    osd_panel(2, 2, 86, 30, COLOR_CYAN);
    osd_textf(4, 2, COLOR_WHITE, COLOR_DARKBLUE, "Channels (%u)%s", (unsigned)g_db.num_channels,
              s_filter.fta_only ? "  [FTA only]" : "");
    for (int i = 0; i < 20 && i < (int)g_db.num_channels; i++) {
        const channel_record_t *c = &g_db.channels[i];
        uint16_t fg = (i == s_cur_ch) ? COLOR_YELLOW : COLOR_WHITE;
        if (!fta_visible(&s_filter, c)) fg = COLOR_DARKGREY;
        osd_textf(4, 4 + i, fg, COLOR_DARKBLUE, "%3d %c %s", i + 1,
                  (c->flags & CH_FLAG_LOCKED) ? '*' : ' ', c->name);
    }
    osd_commit();
}

static void system_info_draw(void)
{
    avdec_status_t av;
    avdec_status(&av);
    tuner_status_t ts;
    tuner_status(&ts);

    osd_clear(COLOR_TRANSPARENT);
    osd_panel(2, 2, 86, 22, COLOR_CYAN);
    osd_text(4, 2, "System information", COLOR_WHITE, COLOR_DARKBLUE);
    osd_textf(4, 4, COLOR_WHITE, COLOR_DARKBLUE, "Firmware   %s (%s)", FW_VERSION, FW_BUILD_DATE);
    osd_textf(4, 5, COLOR_WHITE, COLOR_DARKBLUE, "Chip id    0x%04X rev %u  %u MHz",
              hal_soc_chip_id(), hal_soc_rev_id(), (unsigned)BOARD_CPU_MHZ);
    osd_textf(4, 6, COLOR_WHITE, COLOR_DARKBLUE, "Straps     0x%08X", (unsigned)hal_soc_straps());
    osd_textf(4, 7, COLOR_WHITE, COLOR_DARKBLUE, "Database   seq %u  %u sats %u tps %u ch",
              (unsigned)g_db.seq, (unsigned)g_db.num_sats, (unsigned)g_db.num_tps,
              (unsigned)g_db.num_channels);
    osd_textf(4, 8, COLOR_WHITE, COLOR_DARKBLUE, "Signal     %s  %d.%d dB  BER 1e-%u",
              ts.locked ? "locked" : "no lock", ts.snr_db_x10 / 10, ts.snr_db_x10 % 10,
              ts.ber_log);
    osd_textf(4, 9, COLOR_WHITE, COLOR_DARKBLUE, "Decoder    v=%04X a=%04X  %s",
              av.video_pid, av.audio_pid, av.frozen ? "FROZEN" : "ok");
    osd_textf(4, 10, COLOR_WHITE, COLOR_DARKBLUE, "Network    %s", net_state_name());
    osd_textf(4, 11, COLOR_WHITE, COLOR_DARKBLUE, "SAT>IP     %d client(s), %u ts errors",
              sat2ip_client_count(), (unsigned)g_sat2ip.ts_errors);
    osd_textf(4, 12, COLOR_WHITE, COLOR_DARKBLUE, "Uptime     %u s   tasks %u",
              (unsigned)(hal_millis() / 1000u),
              (unsigned)osal_task_count());
    osd_text(4, 18, "EXIT returns to TV", COLOR_GREY, COLOR_DARKBLUE);
    osd_commit();
}

static void scan_draw(void)
{
    osd_clear(COLOR_TRANSPARENT);
    osd_panel(2, 2, 86, 12, COLOR_CYAN);
    osd_text(4, 2, s_scan.blind ? "Blind scan in progress" : "Transponder scan", COLOR_WHITE, COLOR_DARKBLUE);
    osd_progress(4, 4, 70, s_scan.progress, COLOR_GREEN, COLOR_DARKGREY);
    osd_textf(4, 6, COLOR_WHITE, COLOR_DARKBLUE, "%d%%   %u MHz   tps %u   channels %u",
              s_scan.progress, (unsigned)(s_scan.cursor_khz / 1000u),
              (unsigned)s_scan.found_tps, (unsigned)s_scan.found_channels);
    osd_text(4, 8, "EXIT aborts, results are kept", COLOR_GREY, COLOR_DARKBLUE);
    osd_commit();
}

/* --- key handling -------------------------------------------------------- */

static void key_number(int digit)
{
    if (s_screen != SCREEN_MENU) return;
    switch (digit) {
    case 1:
        scan_begin(&s_scan, 0, 1, 1);
        s_scan_running = 1;
        s_screen = SCREEN_SCAN;
        break;
    case 2: s_screen = SCREEN_LIST; channel_list_draw(); break;
    case 3: ce_list(); banner("Channel editor: see console", 1500); break;
    case 4: epg_dump(); banner("EPG dumped to console", 1500); break;
    case 5: {
        wifiui_t ui;
        wifiui_scan(&ui);
        s_screen = SCREEN_WIFI;
        wifiui_draw_list(&ui);
        break;
    }
    case 6: {
        int r = usb_backup_available() ? usb_backup_export(0, 0) : -1;
        banner(r == 0 ? "Database exported to USB" : "No USB storage", 2000);
        break;
    }
    case 7: s_screen = SCREEN_INFO; system_info_draw(); break;
    case 8:
        pl_set_pin(0, "1234");
        banner("Default PIN 1234 set", 2000);
        break;
    default: break;
    }
}

static void handle_key(uint16_t key)
{
    switch (key) {
    case KEY_POWER:
        pl_relock();
        db_save();
        banner("Stand-by (database saved)", 800);
        return;
    case KEY_VOL_UP:
        if (s_volume < 100) s_volume++;
        avdec_set_volume(s_volume);
        avdec_mute(0);
        s_muted = 0;
        draw_status_line();
        return;
    case KEY_VOL_DOWN:
        if (s_volume > 0) s_volume--;
        avdec_set_volume(s_volume);
        draw_status_line();
        return;
    case KEY_MUTE:
        s_muted = !s_muted;
        avdec_mute(s_muted);
        draw_status_line();
        return;
    case KEY_CH_UP:   zap(1); return;
    case KEY_CH_DOWN: zap(-1); return;
    case KEY_MENU:
        if (s_screen == SCREEN_TV) { s_screen = SCREEN_MENU; menu_draw(); }
        else { s_screen = SCREEN_TV; draw_tv(); }
        return;
    case KEY_EXIT:
        if (s_scan_running) { scan_abort(&s_scan); s_scan_running = 0; db_save(); }
        s_screen = SCREEN_TV;
        draw_tv();
        return;
    case KEY_OK:
        if (s_screen == SCREEN_TV) { s_screen = SCREEN_LIST; channel_list_draw(); }
        else if (s_screen == SCREEN_LIST) { s_screen = SCREEN_TV; draw_tv(); }
        return;
    case KEY_INFO:  system_info_draw(); s_screen = SCREEN_INFO; return;
    case KEY_EPG:   epg_dump(); banner("EPG dumped to console", 1500); return;
    case KEY_FAV:
        if (s_cur_ch >= 0) {
            int on = !(g_db.channels[s_cur_ch].flags & CH_FLAG_FAVORITE);
            ce_set_favorite(s_cur_ch, on);
            banner(on ? "Added to favourites" : "Removed from favourites", 1200);
        }
        return;
    case KEY_SAT: {
        int n = scan_begin(&s_scan, 0, 1, 1);
        if (n == 0) { s_scan_running = 1; s_screen = SCREEN_SCAN; }
        else banner("Nothing to scan", 1500);
        return;
    }
    case KEY_0: key_number(0); return;
    case KEY_1: key_number(1); return;
    case KEY_2: key_number(2); return;
    case KEY_3: key_number(3); return;
    case KEY_4: key_number(4); return;
    case KEY_5: key_number(5); return;
    case KEY_6: key_number(6); return;
    case KEY_7: key_number(7); return;
    case KEY_8: key_number(8); return;
    case KEY_9: key_number(9); return;
    default: return;
    }
}

/* --- tasks --------------------------------------------------------------- */

static void task_ir(void)
{
    ir_event_t ev;
    while (ir_poll(&ev)) {
        hal_printf("[key] %s (addr %02X cmd %02X)\n", ir_key_name(ev.key), ev.addr, ev.cmd);
        handle_key(ev.key);
    }
}

static void task_demux(void)
{
    demux_poll();
    if (s_scan_running) {
        /* One transponder per pass keeps the OSD alive. */
        if (scan_step(&s_scan) == 1) {
            s_scan_running = 0;
            scan_report(&s_scan);
            db_save();
            s_screen = SCREEN_TV;
            banner("Scan finished — database saved", 2500);
            fta_init(&s_filter, s_filter.fta_only);
            if (g_db.num_channels) tune_channel(0, 0);
        }
        scan_draw();
    }
}

static void task_ui(void)
{
    if (s_screen == SCREEN_TV) draw_tv();
    net_poll();
    sat2ip_poll();
}

static void task_health(void)
{
    pl_tick(hal_millis());
    if (avdec_watchdog() && !s_post_fail) {
        s_post_fail = 1;
        hal_printf("[av] decoder stalled, restarting pipeline\n");
        if (s_cur_ch >= 0) tune_channel(s_cur_ch, 0);
    } else if (!avdec_watchdog()) {
        s_post_fail = 0;
    }
}

/* --- boot ---------------------------------------------------------------- */

static void banner_boot(void)
{
    hal_printf("\n=== ALi M3510C DVB-S2 receiver, firmware %s (%s) ===\n",
               FW_VERSION, FW_BUILD_DATE);
    hal_printf("build: freestanding C99, no libc, no heap\n\n");
}

static void init_report(const char *what, int rc)
{
    hal_printf("[init] %-14s %s\n", what, rc == 0 ? "ok" : "FAILED (continuing)");
}

int main(void)
{
    hal_early_init();
    hal_console_init(115200);
    hal_clock_init();
    banner_boot();

    flash_init();
    flash_selftest();                   /* reported, not fatal */
    db_init();

    init_report("display", osd_init());
    init_report("tuner", tuner_init());
    init_report("diseqc", diseqc_init());
    init_report("demux", demux_init());
    init_report("decoder", avdec_init());
    init_report("remote", ir_init());
    init_report("encoder", ch455_probe());
    init_report("network", net_init());
    init_report("sat2ip", sat2ip_init(1, "ALi M3510C"));

    pl_init();
    epg_init();
    fta_init(&s_filter, 0);

    osal_init();
    osal_task_add("ir", task_ir, 20);
    osal_task_add("demux", task_demux, 10);
    osal_task_add("ui", task_ui, 100);
    osal_task_add("health", task_health, 1000);

    if (g_db.num_channels) {
        int ch = (g_db.last_channel < g_db.num_channels) ? g_db.last_channel : 0;
        tune_channel(ch, 0);
        banner(ch_name(s_cur_ch), 2500);
    } else {
        banner("No channels yet — press SAT to scan", 3000);
    }

    hal_printf("[boot] init complete, %s\n", g_db.num_channels ? "tuned" : "awaiting scan");
    osal_run();
    return 0;
}
