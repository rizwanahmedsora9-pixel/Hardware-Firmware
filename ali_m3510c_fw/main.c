/* main.c — AMS NETWORKS DVB-S2 receiver firmware entry point and event loop.
 *
 * Target: ALi M3510C (MIPS32 24KEc, little-endian, bare-metal, no libc, no heap).
 *   text base      : 0x80000200 (boot/crt0.S + linker.ld)
 *   OSD framebuffer: 0xA1C00000 uncached KSEG1 alias of physical 0x01C00000,
 *                    720x576 ARGB1555 (2 bytes/pixel)
 *   front-panel LED: CH455 at 0xB8070004
 *   IR remote      : 0xB8080004 (status) / 0xB8080008 (scancode)
 *
 * Boot & UI state-machine flow:
 *   Stage 1  BOOT SPLASH   : SoC/console/clock -> CH455 "BOOT" -> immediate
 *                            "AMS NETWORKS" splash + progress bar while each
 *                            hardware block initialises -> clear OSD.
 *   Stage 2  LIVE TV       : empty DB -> "No Signal / No Program Found" banner,
 *                            LED "----"; populated DB -> tune last channel.
 *   Stage 3  MAIN MENU     : MENU (0x09) opens the 4-item graphical overlay
 *                            (Installation, Setup Channel, Network Tools, USB),
 *                            LED "MENU"; UP (0x40) / DOWN (0x19) / OK (0x44).
 *   Stage 4  SUB-SCREENS   : OK pushes the selected screen; EXIT (0x45) pops
 *                            back one level, restoring parent cursor, down to TV.
 *
 * Concurrency model: cooperative tasks via osal (ir 20 ms, demux 10 ms,
 * ui 40 ms, health 1000 ms). Scans, Wi-Fi DHCP waits and ping probes advance
 * inside menu_tick(), never in blocking UI loops.
 */
#include <stdint.h>
#include <stddef.h>

#include "drivers/hal_ali3510c.h"
#include "drivers/hal_flash.h"
#include "drivers/hal_osd.h"
#include "drivers/osd_graphics.h"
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
#include "app/menu_engine.h"

#include "net/net_lwip_glue.h"
#include "net/sat2ip_server.h"

#include "os/libc_min.h"
#include "os/osal.h"

#define FW_VERSION          "1.1.0"

#ifndef FW_BUILD_DATE
#define FW_BUILD_DATE       "unspecified"
#endif

/* Boot splash step dwell: long enough on hardware for the logo and each init
 * stage to read clearly (~1.2 s total); the simulator accelerates CP0-count
 * busy-waits automatically (docs/SIMULATOR.md). */
#define BOOT_STAGE_MS       140u
#define BOOT_READY_MS       250u

/* --- application state ---------------------------------------------------- */

static int          s_cur_ch = -1;
static uint16_t     s_tuned_tp = 0xFFFFu;   /* identity of the playing service */
static uint16_t     s_tuned_sid = 0xFFFFu;  /* survives sort / swap / delete   */
static uint8_t      s_volume = 60;
static uint8_t      s_muted;
static uint8_t      s_standby;
static fta_filter_t s_filter;
static uint8_t      s_post_fail;

/* TS tap for SAT>IP: 7 x 188-byte TS packets per RTP payload. */
static uint8_t      s_tap_buf[SAT2IP_RTP_PAYLOAD];
static uint32_t     s_tap_fill;

/* --- zapping & tuning (host services for menu_engine) ---------------------- */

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

static int host_tune_channel(int idx, int user_initiated)
{
    if (idx < 0 || idx >= (int)g_db.num_channels) return -1;
    const channel_record_t *ch = &g_db.channels[idx];

    if (pl_channel_locked(idx) && !pl_session_unlocked(idx)) {
        /* pl_unlock_session() does NOT verify a PIN itself: open the PIN dialog
         * first and only unlock after pl_verify() succeeds. */
        if (user_initiated) menu_request_channel_pin(idx);
        return -2;
    }
    if (ch->tp_idx >= g_db.num_tps) return -3;

    const tp_record_t *tp = &g_db.tps[ch->tp_idx];
    const sat_record_t *sat = &g_db.sats[tp->sat_idx];

    /* Select switch port first, then LNB voltage/tone and tuner PLL. */
    (void)diseqc_set_port10(sat->diseqc_port, 1);
    tp_params_t p = {
        .freq_khz = (uint32_t)tp->freq_mhz * 1000u,
        .symbol_ksps = tp->sym_ksps ? tp->sym_ksps : 27500u,
        .pol = tp->pol,
        .dvbs2 = tp->dvbs2,
        .lo_sel = (sat->lo_high_mhz > sat->lo_low_mhz && sat->lo_low_mhz >= 8000u &&
                   tp->freq_mhz >= 11700u) ? 1 : 0,
    };

    s_cur_ch = idx;
    s_tuned_tp = ch->tp_idx;
    s_tuned_sid = ch->service_id;
    g_db.last_channel = (uint16_t)idx;

    int rc = tuner_tune(&p, 600);
    demux_close_all();
    s_tap_fill = 0;

    if (rc == 0) {
        if (sat2ip_client_count() > 0 && ch->video_pid != 0x1FFF)
            demux_open(ch->video_pid, ts_tap_cb, 0, 0);
        avdec_start(ch->video_pid, ch->audio_pid, ch->pcr_pid,
                    ch->video_type, ch->audio_type);
        avdec_set_volume(s_volume);
        avdec_mute(s_muted);
        epg_begin();                            /* EIT p/f + schedule on this mux */
    } else {
        avdec_stop();
        epg_end();
    }

    if (!menu_is_open()) ch455_show_channel(idx + 1);
    if (user_initiated) menu_show_tv_banner(4000u);
    if (rc != 0 && user_initiated)
        hal_printf("[tv] ch %d: no lock on %u MHz\n", idx + 1, (unsigned)tp->freq_mhz);
    return rc;
}

static int host_current_channel(void)
{
    return (s_cur_ch >= 0 && s_cur_ch < (int)g_db.num_channels) ? s_cur_ch : -1;
}

/* Re-resolve the playing service after channel edits/sorts/deletes. Comparing
 * by (tp_idx, service_id) instead of array index prevents the box from silently
 * switching programmes when a list is sorted or an earlier entry is removed. */
static void host_resync_channel(void)
{
    if (s_cur_ch < 0) return;
    for (uint16_t i = 0; i < g_db.num_channels; i++) {
        if (g_db.channels[i].tp_idx == s_tuned_tp &&
            g_db.channels[i].service_id == s_tuned_sid) {
            s_cur_ch = (int)i;
            g_db.last_channel = i;
            return;
        }
    }
    /* Playing service was deleted: stop decoding cleanly, show No Program. */
    s_cur_ch = -1;
    s_tuned_tp = 0xFFFFu;
    s_tuned_sid = 0xFFFFu;
    avdec_stop();
    epg_end();
    demux_close_all();
}

static void host_show_tv_banner(uint32_t hold_ms) { menu_show_tv_banner(hold_ms); }
static void host_rebuild_filter(void)             { fta_init(&s_filter, g_db.scan_fta_only); }
static void host_save_db(void)                    { (void)db_save(); }

static void host_request_reboot(void)
{
    hal_printf("[ota] rebooting into new firmware\n");
    ch455_sleep(0);
    ch455_show_text("BOOT");
    osdg_boot_splash(100, "Upgrade verified - rebooting...");
    osd_commit();
    hal_delay_ms(300);
    hal_reboot();
}

static const menu_host_ops_t k_host_ops = {
    .tune_channel     = host_tune_channel,
    .current_channel  = host_current_channel,
    .resync_channel   = host_resync_channel,
    .show_tv_banner   = host_show_tv_banner,
    .rebuild_filter   = host_rebuild_filter,
    .save_db          = host_save_db,
    .request_reboot   = host_request_reboot,
};

static void zap(int dir)
{
    if (!g_db.num_channels) {
        menu_notify("Live TV", "No channels stored.", "Press MENU -> Installation -> Satellite Search.");
        return;
    }
    int next = fta_next(&s_filter, s_cur_ch, dir);
    if (next >= 0) (void)host_tune_channel(next, 1);
}

/* --- remote key handling --------------------------------------------------- */

static void dispatch_key(const ir_event_t *ev)
{
    uint16_t key = ev->key;
    hal_printf("[key] scancode 0x%02X -> %s%s\n", ev->cmd,
               ir_key_name(key), ev->repeat ? " (rep)" : "");
    if (key == KEY_NONE) return;

    /* Stand-by gate: only POWER wakes the front panel. */
    if (s_standby) {
        if (key == KEY_POWER && !ev->repeat) {
            s_standby = 0;
            ch455_sleep(0);
            avdec_mute(s_muted);
            menu_invalidate();
            menu_tick(hal_millis());
        }
        return;
    }

    switch (key) {
    case KEY_POWER:
        pl_relock();
        host_save_db();
        ch455_show_text("----");
        ch455_sleep(1);
        avdec_mute(1);
        osd_clear(COLOR_TRANSPARENT);
        osd_commit();
        s_standby = 1;
        ir_flush();
        return;

    case KEY_VOL_UP:
        if (s_volume < 100u) s_volume++;
        avdec_set_volume(s_volume);
        if (s_muted) { s_muted = 0; avdec_mute(0); }
        menu_show_volume(s_volume, s_muted);
        break;

    case KEY_VOL_DOWN:
        if (s_volume > 0u) s_volume--;
        avdec_set_volume(s_volume);
        menu_show_volume(s_volume, s_muted);
        break;

    case KEY_MUTE:
        s_muted = !s_muted;
        avdec_mute(s_muted);
        menu_show_volume(s_volume, s_muted);
        break;

    case KEY_CH_UP:
        if (!menu_is_open()) zap(+1);
        else menu_handle_key(KEY_UP);   /* scroll convenience inside lists */
        break;

    case KEY_CH_DOWN:
        if (!menu_is_open()) zap(-1);
        else menu_handle_key(KEY_DOWN);
        break;

    case KEY_INFO:
        if (menu_is_open() || menu_screen() == UI_SCR_TV) menu_open_system_info();
        break;

    case KEY_EPG:
        if (s_cur_ch >= 0 && epg_count() > 0) {
            const epg_event_t *now_ev = epg_now(g_db.channels[s_cur_ch].service_id);
            const epg_event_t *nxt_ev = epg_next(g_db.channels[s_cur_ch].service_id);
            char a[72], b[72];
            a[0] = b[0] = '\0';
            if (now_ev) epg_format(now_ev, a, sizeof a);
            if (nxt_ev) epg_format(nxt_ev, b, sizeof b);
            menu_notify("EPG - Electronic Program Guide",
                        a[0] ? a : "No present event", b[0] ? b : 0);
            if (!menu_is_open()) menu_show_tv_banner(5000u);
        } else {
            menu_notify("EPG", "No schedule information received.", 0);
        }
        break;

    case KEY_FAV:
        if (!menu_is_open() && s_cur_ch >= 0) {
            int on = !(g_db.channels[s_cur_ch].flags & CH_FLAG_FAVORITE);
            ce_set_favorite(s_cur_ch, on);
            host_save_db();
            menu_notify("Favorites", on ? "Added to favorites" : "Removed from favorites", 0);
        }
        break;

    case KEY_LIST:
        if (!menu_is_open()) { menu_open_channel_list(); break; }
        menu_handle_key(key);
        break;

    default:
        /* MENU (0x09), UP (0x40), DOWN (0x19), OK (0x44), EXIT (0x45),
         * LEFT/RIGHT, SAT, digits and colour keys belong to the UI engine. */
        menu_handle_key(key);
        break;
    }

    /* Commit any screen/banner change now rather than up to 40 ms later in
     * task_ui: every key press gets deterministic immediate visual feedback. */
    menu_render_if_dirty();
}

/* --- cooperative tasks ----------------------------------------------------- */

static void task_ir(void)
{
    ir_event_t ev;
    /* Bound events per pass so a noisy input can never starve demux/UI. */
    for (int n = 0; n < 8 && ir_poll(&ev); n++)
        dispatch_key(&ev);
}

static void task_demux(void)
{
    demux_poll();
}

static void task_ui(void)
{
    menu_tick(hal_millis());
    net_poll();
    sat2ip_poll();
}

static void task_health(void)
{
    pl_tick(hal_millis());
    /* Never "recover" the decoder while the tuner is owned by a blind scan. */
    if (s_standby || menu_scan_active() || s_cur_ch < 0) return;
    if (avdec_watchdog() && !s_post_fail) {
        s_post_fail = 1;
        hal_printf("[av] decoder stalled, restarting pipeline\n");
        (void)host_tune_channel(s_cur_ch, 0);
    } else if (!avdec_watchdog()) {
        s_post_fail = 0;
    }
}

/* --- Stage 1: boot splash + hardware init ---------------------------------- */

static void splash_step(int pct, const char *stage)
{
    osdg_boot_splash(pct, stage);
    osd_commit();
    hal_delay_ms(BOOT_STAGE_MS);
}

static void init_report(const char *what, int rc)
{
    hal_printf("[init] %-14s %s\n", what, rc == 0 ? "ok" : "FAILED (continuing)");
}

static void boot_sequence(void)
{
    /* Earliest possible console + SoC setup so a fault is visible on UART. */
    hal_early_init();
    hal_console_init(115200);
    hal_clock_init();

    hal_printf("\n=== AMS NETWORKS DVB-S2 receiver, firmware %s (%s) ===\n",
               FW_VERSION, FW_BUILD_DATE);
    hal_printf("build: freestanding C99, MIPS32r2 LE, no libc, no heap\n\n");

    /* Front panel and OSD come up before any slow peripheral so power-on
     * feedback is immediate even if flash or tuner probes time out. */
    int led_rc = ch455_init();
    if (led_rc != 0) init_report("front-led", led_rc);
    else hal_printf("[init] %-14s %s\n", "front-led",
                    ch455_has_ack() ? "ok (GPIO ACK polled)" : "queued (MMIO mailbox, no ACK)");
    ch455_show_text("BOOT");

    osdg_set_theme(0);
    init_report("display", osd_init());
    splash_step(5, "Power-on self test...");

    splash_step(14, "Reading SPI flash & channel database...");
    init_report("flash", flash_init());
    (void)flash_selftest();             /* reported, never fatal */
    init_report("database", db_init());

    splash_step(30, "Starting IR remote receiver...");
    init_report("remote", ir_init());

    splash_step(45, "Initializing DVB-S/S2 tuner & DiSEqC...");
    init_report("tuner", tuner_init());
    init_report("diseqc", diseqc_init());

    splash_step(62, "Starting transport demux & A/V decoder...");
    init_report("demux", demux_init());
    init_report("decoder", avdec_init());
    avdec_set_volume(s_volume);

    splash_step(78, "Loading EPG, filters & parental lock...");
    pl_init();
    epg_init();
    fta_init(&s_filter, g_db.scan_fta_only);

    splash_step(90, "Starting network & SAT>IP services...");
    init_report("network", net_init());
    init_report("sat2ip", sat2ip_init(1, "AMS NETWORKS"));

    osal_init();
    osal_task_add("ir", task_ir, 20);
    osal_task_add("demux", task_demux, 10);
    osal_task_add("ui", task_ui, 40);
    osal_task_add("health", task_health, 1000);

    osdg_boot_splash(100, "Ready");
    osd_commit();
    hal_delay_ms(BOOT_READY_MS);

    /* Stage 1 exit: clear splash, discard any key pressed during boot. */
    osd_clear(COLOR_TRANSPARENT);
    osd_commit();
    ir_flush();
}

/* --- entry point ----------------------------------------------------------- */

int main(void)
{
    /* Stage 1: splash + "BOOT" on front panel. */
    boot_sequence();

    /* Stage 2: Live TV — tune last channel if present, else empty-box screen. */
    menu_engine_init(&k_host_ops);
    if (g_db.num_channels > 0) {
        int ch = (g_db.last_channel < g_db.num_channels) ? g_db.last_channel : 0;
        (void)host_tune_channel(ch, 0);
    } else {
        s_cur_ch = -1;
    }
    menu_enter_tv();

    hal_printf("[boot] init complete, %s\n",
               g_db.num_channels ? "tuned" : "no channels - awaiting MENU / scan");

    /* Stages 3 & 4 run inside menu_engine, pumped by the cooperative tasks. */
    osal_run();
    return 0;   /* unreachable: osal_run() is noreturn */
}
