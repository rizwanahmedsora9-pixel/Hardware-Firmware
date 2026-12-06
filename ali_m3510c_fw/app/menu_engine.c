/* menu_engine.c — hierarchical OSD UI state machine for AMS NETWORKS receiver.
 *
 * Screens form a bounded stack rooted at UI_SCR_TV:
 *   TV  --MENU-->  Main Menu
 *                     1. Installation  -> Satellite Search -> Scan Progress
 *                                      -> TP List -> TP Edit
 *                                      -> DiSEqC / LNB Config
 *                     2. Setup Channel -> Edit Channels -> Channel Actions
 *                                      -> Favorites
 *                                      -> Sort Channels
 *                     3. Network Tools -> IP Config / Ping / WiFi / Web-SAT>IP
 *                     4. USB           -> Backup & Restore / Upgrade (.bin)
 *
 * Every list row may be a navigation item, an action button, or an editable
 * value. OK on a value enters edit mode (amber); UP/DOWN then change the value,
 * OK commits, EXIT reverts. Therefore the entire tree works with only the five
 * verified remote keys: MENU 0x09, UP 0x40, DOWN 0x19, OK 0x44, EXIT 0x45.
 */
#include "app/menu_engine.h"

#include "drivers/hal_ali3510c.h"
#include "drivers/hal_osd.h"
#include "drivers/osd_graphics.h"
#include "drivers/driver_ch455.h"
#include "drivers/hal_tuner.h"
#include "drivers/hal_diseqc.h"
#include "drivers/hal_demux.h"
#include "drivers/hal_av_dec.h"
#include "drivers/hal_flash.h"

#include "app/flash_db.h"
#include "app/sat_tp_scan.h"
#include "app/channel_editor.h"
#include "app/fta_filter.h"
#include "app/epg_eit.h"
#include "app/parental_lock.h"
#include "app/wifi_setup_ui.h"
#include "app/usb_db_backup.h"
#include "app/usb_ota_upgrade.h"

#include "net/net_lwip_glue.h"
#include "net/sat2ip_server.h"
#include "os/libc_min.h"
#include "os/osal.h"

#include <stddef.h>

#ifndef FW_VERSION_STR
#define FW_VERSION_STR      "1.1.0"
#endif
#ifndef FW_BUILD_DATE
#define FW_BUILD_DATE       "unspecified"
#endif

/* --- geometry (pixels, 720x576 PAL) --------------------------------------- */
#define WIN_X               48
#define WIN_Y               64
#define WIN_W               (OSD_W - 2 * WIN_X)
#define WIN_H               448
#define ROW_H               38
#define ROW_GAP             4
#define LIST_ROWS_FULL      8
#define LIST_ROWS_NOTE      7
#define SCAN_STEP_MS        40u
#define LIVE_REFRESH_MS     250u
#define TV_BANNER_MS        4000u
#define VOL_OSD_MS          1800u

/* --- stack & global UI state ---------------------------------------------- */

typedef struct {
    ui_screen_t id;
    int         sel;
    int         top;
    int         edit;           /* 1 while editing the focused value row */
    int         saved;          /* value snapshot for cancel-on-EXIT       */
} menu_frame_t;

static menu_frame_t   s_stack[MENU_STACK_DEPTH];
static int            s_depth = 1;
static int            s_dirty = 1;
static uint32_t       s_now;
static menu_host_ops_t s_ops;

/* TV overlay timing. */
static uint32_t       s_tv_banner_until;
static uint32_t       s_vol_until;
static unsigned       s_vol_pct;
static int            s_vol_muted;

/* Installation: search + scan. */
static scan_ctx_t     s_scan;
static int            s_scan_done;
static int            s_cfg_sat;
static int            s_cfg_blind = 1;
static int            s_cfg_pol;              /* 0 = H+V, 1 = H, 2 = V */
static int            s_cfg_sr = 27500;
static uint32_t       s_next_scan_step;

/* Installation: TP list & editor. */
static uint16_t       s_tp_map[MAX_TPS];
static int            s_tp_count;
static int            s_tp_edit_idx = -1;
static tp_record_t    s_tp_work;
static char           s_tp_status[64];

/* Installation: DiSEqC / LNB editor. */
static int            s_diseqc_sat;
static sat_record_t   s_sat_work;
static int            s_lnb_preset;
static int            s_tone_mode;            /* 0 auto, 1 on, 2 off */
static int            s_lnb_on = 1;
static char           s_diseqc_status[64];

/* Setup Channel. */
static int            s_ch_target;
static uint16_t       s_chlist_map[MAX_CHANNELS];
static int            s_chlist_count;

/* Network Tools. */
static int            s_use_dhcp = 1;
static uint8_t        s_static_ip[4]   = { 192, 168, 1, 50 };
static uint8_t        s_static_gw[4]   = { 192, 168, 1, 1 };
static uint8_t        s_static_mask[4] = { 255, 255, 255, 0 };
static uint8_t        s_ping_ip[4]     = { 192, 168, 1, 1 };
static int            s_ping_running;
static int            s_ping_sock = -1;
static int            s_ping_sent, s_ping_recv;
static uint32_t       s_ping_next_ms, s_ping_sent_ms, s_ping_rtt_ms;
static int            s_ping_waiting;
static char           s_ping_status[48];
static wifiui_t       s_wifi;
static int            s_wifi_connecting;
static uint32_t       s_wifi_deadline;
static char           s_wifi_status[64];

/* USB & OTA. */
static char           s_usb_status[64];
static int            s_usb_pct = -1;
static int            s_ota_valid;
static ota_part_t     s_ota_part = OTA_PART_MAINCODE;
static int            s_ota_running;
static int            s_ota_done;
static int            s_ota_rc;
static int            s_ota_pct;
static int            s_ota_drawn_pct = -1;
static char           s_ota_stage[32];

/* On-screen keyboard. */
enum { KB_PURPOSE_RENAME = 0, KB_PURPOSE_WIFI = 1 };
static int            s_kb_purpose;
static int            s_kb_target;
static char           s_kb_buf[WIFI_PASS_LEN];
static int            s_kb_len;
static int            s_kb_max;
static int            s_kb_cell;
static int            s_kb_shift;
static int            s_kb_masked;

/* Confirmation dialog. */
enum {
    CONFIRM_NONE = 0,
    CONFIRM_OTA_START,
    CONFIRM_CH_DELETE,
    CONFIRM_CH_DELETE_ALL,
    CONFIRM_PURGE_SCRAMBLED,
    CONFIRM_DB_RESTORE,
    CONFIRM_TP_DELETE,
    CONFIRM_FACTORY_RESET,
};
static int            s_confirm_act;
static int            s_confirm_arg;
static char           s_confirm_title[32];
static char           s_confirm_l1[52];
static char           s_confirm_l2[52];

/* Message dialog. */
static char           s_msg_title[32];
static char           s_msg_l1[52];
static char           s_msg_l2[52];
static uint32_t       s_msg_until;

/* 4-digit PIN screen. Operable with only UP/DOWN (digit +/-), LEFT/RIGHT
 * (cursor position), OK (advance / submit), EXIT (cancel), plus 0..9 keys. */
enum {
    PIN_PURPOSE_TUNE = 0,       /* unlock & tune s_pin_arg channel            */
    PIN_PURPOSE_LOCK_TOGGLE,    /* verify before toggling CH_FLAG_LOCKED      */
    PIN_PURPOSE_SET_PIN,        /* verify old PIN -> stage 1 enters new PIN   */
    PIN_PURPOSE_CONFIRM,        /* verify before running a saved confirmation */
};
static int            s_pin_purpose;
static int            s_pin_arg;
static int            s_pin_stage;          /* 0 = verify, 1 = enter new PIN  */
static int            s_pin_pos;
static char           s_pin_digits[5];
static int            s_pin_len;
/* Saved confirmation while the PIN screen sits on top of it. */
static int            s_pend_confirm_act;
static int            s_pend_confirm_arg;
static char           s_pend_title[32];
static char           s_pend_l1[52];
static char           s_pend_l2[52];

static uint32_t       s_last_live_draw;

/* --- small utilities ------------------------------------------------------ */

static void copy_str(char *dst, size_t cap, const char *src)
{
    if (!dst || cap == 0) return;
    if (!src) src = "";
    size_t n = strlen(src);
    if (n >= cap) n = cap - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static int clampi(int v, int lo, int hi)
{
    if (hi < lo) return lo;
    return v < lo ? lo : (v > hi ? hi : v);
}

static int wrapi(int v, int n)
{
    if (n <= 0) return 0;
    v %= n;
    return v < 0 ? v + n : v;
}

static void ch_name_safe(int idx, char *out, size_t cap);

static menu_frame_t *cur(void) { return &s_stack[s_depth - 1]; }

void menu_invalidate(void) { s_dirty = 1; }

static void update_led_for_state(void)
{
    ui_screen_t id = cur()->id;
    if (s_ota_running)          { ch455_show_text("UPG "); return; }
    if (menu_scan_active())     { ch455_show_text("SCAN"); return; }
    if (id == UI_SCR_TV) {
        int ch = s_ops.current_channel ? s_ops.current_channel() : -1;
        if (ch >= 0 && ch < (int)g_db.num_channels) ch455_show_channel(ch + 1);
        else ch455_show_text("----");
    } else {
        ch455_show_text("MENU");
    }
}

static void refresh_tv_view(void)
{
    if (cur()->id != UI_SCR_TV) return;
    int ch = s_ops.current_channel ? s_ops.current_channel() : -1;
    const osdg_theme_t *t = osdg_theme();

    if ((int32_t)(s_now - s_vol_until) < 0) {
        osd_clear(COLOR_TRANSPARENT);
        osdg_volume_osd(s_vol_pct, s_vol_muted);
        return;
    }

    if (ch < 0 || ch >= (int)g_db.num_channels) {
        osdg_no_program_screen("The channel database is empty.", 1);
        return;
    }

    if ((int32_t)(s_now - s_tv_banner_until) < 0) {
        const channel_record_t *c = &g_db.channels[ch];
        const tp_record_t *tp = (c->tp_idx < g_db.num_tps) ? &g_db.tps[c->tp_idx] : 0;
        const sat_record_t *sat = (tp && tp->sat_idx < g_db.num_sats) ? &g_db.sats[tp->sat_idx] : 0;
        tuner_status_t ts;
        tuner_status(&ts);

        /* Packed DB names are fixed-width and NOT guaranteed NUL-terminated:
         * always pass through bounded NUL-terminated copies before %s. */
        char cname[CH_NAME_LEN + 1], sname[SAT_NAME_LEN + 1];
        ch_name_safe(ch, cname, sizeof cname);
        copy_str(sname, sizeof sname, "(unknown)");
        if (sat) {
            size_t sn = 0;
            while (sn < SAT_NAME_LEN && sat->name[sn]) sn++;
            memcpy(sname, sat->name, sn);
            sname[sn] = '\0';
        }

        char hdr[96], l1[96], l2[128];
        snprintf(hdr, sizeof hdr, "%04d  %s%s%s", ch + 1, cname[0] ? cname : "(unnamed)",
                 (c->flags & CH_FLAG_SCRAMBLED) ? "  [$]" : "",
                 (c->flags & CH_FLAG_RADIO) ? "  [RADIO]" : "");
        if (tp) {
            snprintf(l1, sizeof l1, "%s  |  %u %c %u ksps  DVB-%s", sname,
                     (unsigned)tp->freq_mhz, tp->pol ? 'V' : 'H',
                     (unsigned)tp->sym_ksps, tp->dvbs2 ? "S2" : "S");
        } else {
            copy_str(l1, sizeof l1, "Transponder data missing");
        }
        const epg_event_t *now_ev = epg_now(c->service_id);
        if (now_ev) {
            char epg_txt[72];
            epg_format(now_ev, epg_txt, sizeof epg_txt);
            snprintf(l2, sizeof l2, "%s  %d.%d dB  |  %s",
                     ts.locked ? "LOCK" : "NO SIGNAL",
                     ts.snr_db_x10 / 10, ts.snr_db_x10 % 10, epg_txt);
        } else {
            snprintf(l2, sizeof l2, "%s  SNR %d.%d dB  AGC %u%%  |  No EPG info",
                     ts.locked ? "LOCKED" : "NO SIGNAL",
                     ts.snr_db_x10 / 10, ts.snr_db_x10 % 10, (unsigned)ts.agc_pct);
        }
        osdg_tv_banner(hdr, l1, l2, ts.locked ? t->ok : t->warn);
        return;
    }

    /* No overlay active: transparent OSD lets full-screen decoded video through. */
    osd_clear(COLOR_TRANSPARENT);
}

static void push_screen(ui_screen_t id)
{
    if (s_depth >= MENU_STACK_DEPTH) {
        hal_printf("[ui] screen stack full, refusing push %d\n", (int)id);
        return;
    }
    menu_frame_t *f = &s_stack[s_depth++];
    memset(f, 0, sizeof *f);
    f->id = id;
    update_led_for_state();
    s_dirty = 1;
}

static void pop_screen(void)
{
    if (s_depth > 1) s_depth--;
    cur()->edit = 0;
    update_led_for_state();
    s_dirty = 1;
}

static void scroll_into_view(menu_frame_t *f, int count, int visible)
{
    f->sel = clampi(f->sel, 0, count > 0 ? count - 1 : 0);
    if (f->sel < f->top) f->top = f->sel;
    if (f->sel >= f->top + visible) f->top = f->sel - visible + 1;
    f->top = clampi(f->top, 0, (count > visible) ? count - visible : 0);
}

/* --- shared chrome helpers ------------------------------------------------ */

static const osdg_keyhint_t k_hints_edit[] = {
    { "UP/DN", "Change / Move", 0 }, { "OK", "Edit / Select", COLOR_GREEN }, { "EXIT", "Back", COLOR_RED },
};
static const osdg_keyhint_t k_hints_back[] = {
    { "OK", "Continue", COLOR_GREEN }, { "EXIT", "Back", COLOR_RED },
};

static void draw_keybar_default(const osdg_keyhint_t *hints, int n)
{
    osdg_keybar(WIN_X + 2, WIN_Y + WIN_H - 38, WIN_W - 4, 36, hints, n);
}

static void draw_note(const char *note, uint16_t color)
{
    if (!note || !note[0]) return;
    const osdg_theme_t *t = osdg_theme();
    osdg_text_clipped(WIN_X + 18, WIN_Y + WIN_H - 62, WIN_W - 36, note,
                      color ? color : t->text_dim, 0, 0);
}

/* Descriptor for one rendered list row. */
typedef struct {
    const char *label;
    const char *value;
    int         has_sub;
    int         editable;
} row_desc_t;

typedef struct {
    const char *title;
    const char *tag;
    int         count;
    int         has_note;
    const char *note;
    uint16_t    note_color;
    const osdg_keyhint_t *hints;
    int         hint_count;
} list_view_t;

static void draw_list_frame(const list_view_t *v, row_desc_t (*get_row)(int row, char *valbuf, size_t cap))
{
    osd_clear(COLOR_TRANSPARENT);
    osdg_rect_t body = osdg_window(WIN_X, WIN_Y, WIN_W, WIN_H, v->title, v->tag);
    int visible = v->has_note ? LIST_ROWS_NOTE : LIST_ROWS_FULL;
    menu_frame_t *f = cur();
    scroll_into_view(f, v->count, visible);

    int lx = body.x + 2;
    int lw = body.w - 14;
    int ly = body.y + 2;

    if (v->count == 0) {
        osdg_text(lx + 12, ly + 24, "Nothing to show.", osdg_theme()->text_dim, 0, 0);
    }
    for (int i = 0; i < visible && (f->top + i) < v->count; i++) {
        int row = f->top + i;
        char valbuf[64];
        valbuf[0] = '\0';
        row_desc_t d = get_row(row, valbuf, sizeof valbuf);
        int selected = (row == f->sel);
        int editing = selected && f->edit;
        const char *val = d.value ? d.value : (valbuf[0] ? valbuf : 0);
        /* While editing, wrap value in < > so focus state is unmistakable. */
        char editval[68];
        if (editing && val) {
            snprintf(editval, sizeof editval, "< %s >", val);
            val = editval;
        }
        osdg_list_row(lx, ly + i * (ROW_H + ROW_GAP), lw, ROW_H,
                      selected, editing, d.label, val, d.has_sub);
    }
    osdg_scrollbar(body.x + body.w - 6, ly, visible * (ROW_H + ROW_GAP) - ROW_GAP,
                   v->count, visible, f->top);

    if (v->has_note) draw_note(v->note, v->note_color);
    draw_keybar_default(v->hints ? v->hints : k_hints_edit,
                        v->hints ? v->hint_count : 3);
}

/* --- public state queries ------------------------------------------------- */

int menu_is_open(void) { return cur()->id != UI_SCR_TV; }
ui_screen_t menu_screen(void) { return cur()->id; }
int menu_scan_active(void)
{
    return cur()->id == UI_SCR_SCAN_PROGRESS && !s_scan_done &&
           s_scan.state != SCAN_DONE && s_scan.state != SCAN_ABORTED;
}

const char *menu_screen_name(ui_screen_t s)
{
    switch (s) {
    case UI_SCR_TV: return "Live TV";
    case UI_SCR_MAIN_MENU: return "Main Menu";
    case UI_SCR_INSTALL: return "Installation";
    case UI_SCR_SAT_SEARCH: return "Satellite Search";
    case UI_SCR_SCAN_PROGRESS: return "Channel Search";
    case UI_SCR_TP_LIST: return "TP List";
    case UI_SCR_TP_EDIT: return "Edit Transponder";
    case UI_SCR_DISEQC: return "DiSEqC / LNB Config";
    case UI_SCR_SETUP_CH: return "Setup Channel";
    case UI_SCR_CH_EDIT: return "Edit Channels";
    case UI_SCR_CH_ACTION: return "Channel Options";
    case UI_SCR_FAVORITES: return "Favorites";
    case UI_SCR_CH_SORT: return "Sort Channels";
    case UI_SCR_NETWORK: return "Network Tools";
    case UI_SCR_NET_IP: return "IP Configuration";
    case UI_SCR_NET_PING: return "Ping / Reachability";
    case UI_SCR_NET_WIFI: return "WiFi Setup";
    case UI_SCR_NET_WEB: return "Web Control & SAT>IP";
    case UI_SCR_USB: return "USB";
    case UI_SCR_USB_BACKUP: return "USB Backup & Restore";
    case UI_SCR_USB_UPGRADE: return "USB Upgrade";
    case UI_SCR_OTA_PROGRESS: return "Firmware Upgrade";
    case UI_SCR_CH_LIST: return "Channel List";
    case UI_SCR_SYSINFO: return "System Information";
    case UI_SCR_KEYBOARD: return "Text Input";
    case UI_SCR_PIN: return "Parental Lock PIN";
    case UI_SCR_CONFIRM: return "Confirm";
    case UI_SCR_MESSAGE: return "Message";
    default: return "?";
    }
}

/* --- messages & confirmations --------------------------------------------- */

void menu_notify(const char *title, const char *line1, const char *line2)
{
    if (cur()->id == UI_SCR_TV) {
        /* In TV mode a transient OSD banner is less intrusive than a modal. */
        osd_clear(COLOR_TRANSPARENT);
        osdg_tv_banner(title ? title : "AMS NETWORKS", line1, line2, osdg_theme()->accent);
        s_tv_banner_until = s_now + 2500u;
        osd_commit();
        return;
    }
    copy_str(s_msg_title, sizeof s_msg_title, title ? title : "Notice");
    copy_str(s_msg_l1, sizeof s_msg_l1, line1);
    copy_str(s_msg_l2, sizeof s_msg_l2, line2);
    s_msg_until = s_now + 3000u;
    if (cur()->id != UI_SCR_MESSAGE) push_screen(UI_SCR_MESSAGE);
    s_dirty = 1;
}

static void open_pin(int purpose, int arg)
{
    s_pin_purpose = purpose;
    s_pin_arg = arg;
    s_pin_stage = (purpose == PIN_PURPOSE_SET_PIN && !pl_enabled()) ? 1 : 0;
    s_pin_pos = 0;
    s_pin_len = 0;
    memset(s_pin_digits, '0', 4);
    s_pin_digits[4] = '\0';
    if (cur()->id != UI_SCR_PIN) push_screen(UI_SCR_PIN);
    s_dirty = 1;
}

/* Ask a confirmation; if parental PIN is enabled, verify PIN first. */
static void ask_confirm(int act, int arg, const char *title, const char *l1, const char *l2)
{
    if (pl_enabled() && (act == CONFIRM_OTA_START || act == CONFIRM_CH_DELETE_ALL ||
                         act == CONFIRM_DB_RESTORE || act == CONFIRM_FACTORY_RESET)) {
        s_pend_confirm_act = act;
        s_pend_confirm_arg = arg;
        copy_str(s_pend_title, sizeof s_pend_title, title);
        copy_str(s_pend_l1, sizeof s_pend_l1, l1);
        copy_str(s_pend_l2, sizeof s_pend_l2, l2);
        open_pin(PIN_PURPOSE_CONFIRM, 0);
        return;
    }
    s_confirm_act = act;
    s_confirm_arg = arg;
    copy_str(s_confirm_title, sizeof s_confirm_title, title);
    copy_str(s_confirm_l1, sizeof s_confirm_l1, l1);
    copy_str(s_confirm_l2, sizeof s_confirm_l2, l2);
    push_screen(UI_SCR_CONFIRM);
    cur()->sel = 1;             /* 1 = NO / Cancel — safe default on blind OK */
}

void menu_request_channel_pin(int ch_idx)
{
    if (!pl_channel_locked(ch_idx) || pl_session_unlocked(ch_idx)) {
        if (s_ops.tune_channel) s_ops.tune_channel(ch_idx, 1);
        return;
    }
    open_pin(PIN_PURPOSE_TUNE, ch_idx);
}

/* --- database post-edit reconciliation ------------------------------------ */

static void after_db_edit(void)
{
    if (s_ops.resync_channel) s_ops.resync_channel();
    if (s_ops.rebuild_filter) s_ops.rebuild_filter();
    if (s_ops.save_db) s_ops.save_db();
    update_led_for_state();
    s_dirty = 1;
}

/* --- Installation: helpers ------------------------------------------------ */

static void sat_label(int sat_idx, char *out, size_t cap)
{
    if (sat_idx < 0 || sat_idx >= (int)g_db.num_sats) {
        copy_str(out, cap, "(none)");
        return;
    }
    const sat_record_t *s = &g_db.sats[sat_idx];
    int orb = s->orbital_x10;
    char ew = (orb >= 0) ? 'E' : 'W';
    if (orb < 0) orb = -orb;
    char name[SAT_NAME_LEN + 1];
    memcpy(name, s->name, SAT_NAME_LEN);
    name[SAT_NAME_LEN] = '\0';
    snprintf(out, cap, "%s %d.%d%c", name[0] ? name : "Sat", orb / 10, orb % 10, ew);
}

static void rebuild_tp_map(void)
{
    s_tp_count = 0;
    uint8_t sat = (s_cfg_sat < (int)g_db.num_sats) ? (uint8_t)s_cfg_sat : 0;
    for (uint16_t i = 0; i < g_db.num_tps; i++)
        if (g_db.tps[i].sat_idx == sat) s_tp_map[s_tp_count++] = i;
}

static int lnb_preset_of(const sat_record_t *s)
{
    if (s->lo_low_mhz == 9750u && s->lo_high_mhz == 10600u) return 1;
    if (s->lo_low_mhz == 10750u && s->lo_high_mhz == 10750u) return 2;
    if (s->lo_low_mhz == 11300u && s->lo_high_mhz == 11300u) return 3;
    return 0;   /* C-band 5150 */
}

static void load_diseqc_work(int sat_idx)
{
    if (g_db.num_sats == 0) return;
    s_diseqc_sat = clampi(sat_idx, 0, (int)g_db.num_sats - 1);
    s_sat_work = g_db.sats[s_diseqc_sat];
    s_lnb_preset = lnb_preset_of(&s_sat_work);
    s_tone_mode = (s_sat_work.flags & SAT_FLAG_22K) ? 0 : 2;
    s_lnb_on = 1;
    s_diseqc_status[0] = '\0';
}

static void apply_lnb_preset(void)
{
    switch (s_lnb_preset) {
    case 1: s_sat_work.lo_low_mhz = 9750;  s_sat_work.lo_high_mhz = 10600; break;
    case 2: s_sat_work.lo_low_mhz = 10750; s_sat_work.lo_high_mhz = 10750; break;
    case 3: s_sat_work.lo_low_mhz = 11300; s_sat_work.lo_high_mhz = 11300; break;
    default: s_sat_work.lo_low_mhz = 5150; s_sat_work.lo_high_mhz = 5150; break;
    }
    if (s_sat_work.lo_high_mhz != s_sat_work.lo_low_mhz) s_sat_work.flags |= SAT_FLAG_22K;
    else s_sat_work.flags &= (uint8_t)~SAT_FLAG_22K;
}

static void rebuild_chlist_map(void)
{
    s_chlist_count = 0;
    for (uint16_t i = 0; i < g_db.num_channels; i++) {
        if (g_db.channels[i].flags & CH_FLAG_LOCKED) {
            if (!pl_session_unlocked(i)) continue;
        }
        s_chlist_map[s_chlist_count++] = i;
    }
}

/* --- Network: non-blocking UDP echo probe & WiFi --------------------------- */

static void ping_stop(void)
{
    if (s_ping_sock >= 0) {
        const net_lwip_ops_t *ops = net_lwip_ops();
        if (ops && ops->close) ops->close(s_ping_sock);
        s_ping_sock = -1;
    }
    s_ping_running = 0;
    s_ping_waiting = 0;
}

static void ping_start(void)
{
    ping_stop();
    s_ping_sent = s_ping_recv = 0;
    s_ping_rtt_ms = 0;
    s_ping_status[0] = '\0';
    if (!net_lwip_ready() || !net_link_up()) {
        copy_str(s_ping_status, sizeof s_ping_status, "Network offline (no link / no stack)");
        return;
    }
    const net_lwip_ops_t *ops = net_lwip_ops();
    if (!ops || !ops->udp_open || !ops->udp_send) {
        copy_str(s_ping_status, sizeof s_ping_status, "Stack has no UDP probe support");
        return;
    }
    s_ping_sock = ops->udp_open(40000);
    if (s_ping_sock < 0) {
        copy_str(s_ping_status, sizeof s_ping_status, "Could not open UDP socket");
        return;
    }
    s_ping_running = 1;
    s_ping_next_ms = s_now;
    copy_str(s_ping_status, sizeof s_ping_status, "Probing (UDP echo port 7)...");
}

static void ping_tick(void)
{
    if (!s_ping_running) return;
    const net_lwip_ops_t *ops = net_lwip_ops();
    if (!ops || s_ping_sock < 0) { ping_stop(); return; }

    uint32_t dst = ((uint32_t)s_ping_ip[0] << 24) | ((uint32_t)s_ping_ip[1] << 16) |
                   ((uint32_t)s_ping_ip[2] << 8) | (uint32_t)s_ping_ip[3];

    if (s_ping_waiting) {
        if (ops->udp_recv) {
            uint8_t buf[64];
            uint32_t from = 0; uint16_t port = 0;
            int n = ops->udp_recv(s_ping_sock, buf, sizeof buf, &from, &port);
            if (n > 0 && from == dst) {
                s_ping_recv++;
                s_ping_rtt_ms = s_now - s_ping_sent_ms;
                s_ping_waiting = 0;
                s_ping_next_ms = s_now + 800u;
                s_dirty = 1;
            }
        }
        if (s_ping_waiting && (int32_t)(s_now - s_ping_sent_ms) >= 1000) {
            s_ping_waiting = 0;             /* timed out */
            s_ping_next_ms = s_now + 100u;
            s_dirty = 1;
        }
    } else if (s_ping_sent < 4 && (int32_t)(s_now - s_ping_next_ms) >= 0) {
        uint8_t payload[16];
        memset(payload, 'A', sizeof payload);
        memcpy(payload, &s_now, 4);
        (void)ops->udp_send(s_ping_sock, dst, 7, payload, sizeof payload);
        s_ping_sent++;
        s_ping_sent_ms = s_now;
        s_ping_waiting = 1;
        s_dirty = 1;
    } else if (s_ping_sent >= 4) {
        snprintf(s_ping_status, sizeof s_ping_status, "Done: %d/4 replies, %d%% loss",
                 s_ping_recv, (4 - s_ping_recv) * 25);
        ping_stop();
        s_dirty = 1;
    }
}

static void wifi_begin_connect(const char *ssid, const char *pass)
{
    copy_str((char *)g_db.wifi_ssid, WIFI_SSID_LEN, ssid);
    copy_str((char *)g_db.wifi_pass, WIFI_PASS_LEN, pass);
    g_db.flags |= DB_FLAG_WIFI_ON;
    if (s_ops.save_db) s_ops.save_db();

    int r = net_wifi_connect(ssid, pass);
    if (r != 0) {
        s_wifi_connecting = 0;
        snprintf(s_wifi_status, sizeof s_wifi_status,
                 "Connect failed (%d): no adapter/stack", r);
    } else {
        s_wifi_connecting = 1;
        s_wifi_deadline = s_now + 15000u;
        copy_str(s_wifi_status, sizeof s_wifi_status, "Associating / DHCP...");
    }
    s_dirty = 1;
}

static void wifi_tick(void)
{
    if (!s_wifi_connecting) return;
    if (net_link_up()) {
        uint32_t ip = net_local_ip();
        s_wifi_connecting = 0;
        snprintf(s_wifi_status, sizeof s_wifi_status, "Connected: %u.%u.%u.%u",
                 (unsigned)((ip >> 24) & 0xFFu), (unsigned)((ip >> 16) & 0xFFu),
                 (unsigned)((ip >> 8) & 0xFFu), (unsigned)(ip & 0xFFu));
        s_dirty = 1;
    } else if ((int32_t)(s_now - s_wifi_deadline) >= 0) {
        s_wifi_connecting = 0;
        copy_str(s_wifi_status, sizeof s_wifi_status, "Timeout: no IP (check password/signal)");
        s_dirty = 1;
    }
}

/* --- USB: real maincode backup & OTA --------------------------------------- */

static uint32_t build_date_number(void)
{
    /* FW_BUILD_DATE is "YYYY-MM-DD" from the build system. */
    const char *d = FW_BUILD_DATE;
    if (strlen(d) < 10) return 0;
    uint32_t y = 0, m = 0, day = 0;
    for (int i = 0; i < 4; i++) {
        if (d[i] < '0' || d[i] > '9') return 0;
        y = y * 10u + (uint32_t)(d[i] - '0');
    }
    if (d[5] >= '0' && d[5] <= '9' && d[6] >= '0' && d[6] <= '9')
        m = (uint32_t)(d[5] - '0') * 10u + (uint32_t)(d[6] - '0');
    if (d[8] >= '0' && d[8] <= '9' && d[9] >= '0' && d[9] <= '9')
        day = (uint32_t)(d[8] - '0') * 10u + (uint32_t)(d[9] - '0');
    return y * 10000u + m * 100u + day;
}

static void draw_ota_progress(void);

/* Stream PART_MAINCODE into AMSBACKUP.BIN in the OTA container format so the
 * backup can later be validated with ota_check(). Bootloader 0x0..0x1FFFF is
 * never read into the file — backing it up would invite flashing an unknown
 * bootloader onto a different board. */
static int usb_backup_maincode(void)
{
    if (!usb_backup_available()) return -1;
    const usb_backup_io_t *io = usb_backup_io();
    if (!io || !io->open_write || !io->write || !io->close) return -1;

    const uint32_t len = PART_MAINCODE_SIZE;
    ota_header_t h;
    memset(&h, 0, sizeof h);
    memcpy(h.magic, OTA_MAGIC, 8);
    h.version = 1;
    h.payload_len = len;
    h.build_date = build_date_number();
    h.payload_crc = flash_crc32(PART_MAINCODE, len);
    h.header_crc = crc32_ieee(&h, offsetof(ota_header_t, header_crc), 0);

    if (io->open_write("AMSBACKUP.BIN", OTA_HDR_LEN + len) != 0) return -2;
    if (io->write(&h, sizeof h) != 0) { io->close(); return -3; }

    uint8_t buf[FLASH_SECTOR_SIZE];
    for (uint32_t off = 0; off < len; off += FLASH_SECTOR_SIZE) {
        if (flash_read(PART_MAINCODE + off, buf, FLASH_SECTOR_SIZE) != 0 ||
            io->write(buf, FLASH_SECTOR_SIZE) != 0) {
            io->close();
            return -4;
        }
        if ((off & 0xFFFFu) == 0u) {
            s_usb_pct = (int)(off * 100u / len);
            s_dirty = 1;
            menu_render_if_dirty();
        }
    }
    io->close();
    s_usb_pct = 100;
    return 0;
}

static void ota_progress_cb(int pct, const char *stage)
{
    s_ota_pct = pct;
    copy_str(s_ota_stage, sizeof s_ota_stage, stage);
    /* ota_apply calls back per 256-byte page; redrawing at most once per
     * percent keeps SPI writes fast while still animating smoothly. */
    if (pct != s_ota_drawn_pct) {
        s_ota_drawn_pct = pct;
        draw_ota_progress();
        osd_commit();
    }
}

static void ota_validate_now(void)
{
    if (!usb_backup_available()) { s_ota_valid = -1; return; }
    s_ota_valid = ota_check("FIRMWARE.BIN");
}

static const char *ota_err_text(int rc)
{
    switch (rc) {
    case 0:  return "FIRMWARE.BIN valid (magic + header CRC + payload CRC)";
    case -1: return "No USB storage transport bound";
    case -2: return "FIRMWARE.BIN not found on USB drive";
    case -3: return "Short read on FIRMWARE.BIN header";
    case -4: return "Invalid image (bad magic, size or CRC32)";
    default: return "Validation error";
    }
}

static void ota_start_now(void)
{
    s_ota_running = 1;
    s_ota_done = 0;
    s_ota_pct = 0;
    s_ota_drawn_pct = -1;
    copy_str(s_ota_stage, sizeof s_ota_stage, "validating");
    update_led_for_state();
    ir_flush();

    s_ota_rc = ota_apply("FIRMWARE.BIN", s_ota_part, ota_progress_cb);

    s_ota_running = 0;
    s_ota_done = 1;
    update_led_for_state();
    ir_flush();
    if (s_ota_rc == 0 && s_ops.save_db) s_ops.save_db();
    hal_printf("[ota] UI upgrade finished rc=%d\n", s_ota_rc);
    s_dirty = 1;
}

/* --- Confirmation execution ----------------------------------------------- */

static void exec_confirm(void)
{
    int act = s_confirm_act;
    int arg = s_confirm_arg;
    s_confirm_act = CONFIRM_NONE;
    pop_screen();                           /* leave confirm dialog first */

    switch (act) {
    case CONFIRM_OTA_START:
        push_screen(UI_SCR_OTA_PROGRESS);
        menu_render_if_dirty();
        ota_start_now();
        break;

    case CONFIRM_CH_DELETE:
        if (ce_delete(arg) == 0) {
            after_db_edit();
            pop_screen();                   /* back from channel actions */
            menu_notify("Channel Editor", "Channel deleted.", 0);
        }
        break;

    case CONFIRM_CH_DELETE_ALL:
        ce_delete_all();
        after_db_edit();
        menu_notify("Setup Channel", "All channels deleted.", "Run Installation to scan again.");
        break;

    case CONFIRM_PURGE_SCRAMBLED: {
        int removed = fta_purge_scrambled();
        after_db_edit();
        char msg[48];
        snprintf(msg, sizeof msg, "Removed %d scrambled channel(s).", removed);
        menu_notify("Sort / Filter", msg, 0);
        break;
    }

    case CONFIRM_DB_RESTORE: {
        ch455_show_text("LOAD");
        int r = usb_backup_import(0);
        update_led_for_state();
        if (r == 0) {
            after_db_edit();
            if (g_db.num_channels > 0 && s_ops.tune_channel)
                s_ops.tune_channel(g_db.last_channel < g_db.num_channels ? g_db.last_channel : 0, 0);
            menu_notify("USB Restore", "Channel database restored.", 0);
        } else {
            snprintf(s_usb_status, sizeof s_usb_status, "Restore failed (%d)", r);
            menu_notify("USB Restore", "Restore failed - file rejected.", 0);
        }
        break;
    }

    case CONFIRM_TP_DELETE:
        if (arg >= 0 && arg < (int)g_db.num_tps) {
            for (uint16_t i = 0; i < g_db.num_channels; i++) {
                if (g_db.channels[i].tp_idx == (uint16_t)arg) {
                    menu_notify("TP List", "TP is used by channels.", "Delete its channels first.");
                    return;
                }
            }
            memmove(&g_db.tps[arg], &g_db.tps[arg + 1],
                    sizeof(tp_record_t) * (size_t)(g_db.num_tps - 1 - arg));
            g_db.num_tps--;
            for (uint16_t i = 0; i < g_db.num_channels; i++)
                if (g_db.channels[i].tp_idx > (uint16_t)arg) g_db.channels[i].tp_idx--;
            after_db_edit();
            rebuild_tp_map();
            menu_notify("TP List", "Transponder deleted.", 0);
        }
        break;

    case CONFIRM_FACTORY_RESET:
        db_factory_defaults();
        after_db_edit();
        menu_notify("Factory Reset", "Settings & channels reset to defaults.",
                    "Reboot to restart services cleanly.");
        break;

    default:
        break;
    }
}

/* --- PIN screen ------------------------------------------------------------ */

static void pin_submit(void)
{
    char pin5[5];
    memcpy(pin5, s_pin_digits, 5);

    if (s_pin_purpose == PIN_PURPOSE_SET_PIN && s_pin_stage == 1) {
        /* Stage 1: set new PIN (old PIN was already verified if enabled). */
        int r = pl_set_pin(0, pin5);
        pop_screen();
        if (r == 0) {
            after_db_edit();
            menu_notify("Parental Lock", pl_enabled() ? "PIN updated successfully." : "Parental lock disabled (0000).", 0);
        } else {
            menu_notify("Parental Lock", "PIN change failed.", 0);
        }
        return;
    }

    int r = pl_verify(pin5);
    if (r == -2) {
        uint32_t left = pl_lockout_remaining_ms();
        char msg[48];
        snprintf(msg, sizeof msg, "Locked out for %u s.", (unsigned)(left / 1000u));
        pop_screen();
        menu_notify("Parental Lock", "Too many wrong attempts.", msg);
        return;
    }
    if (r != 0) {
        char msg[52];
        snprintf(msg, sizeof msg, "Wrong PIN. %u attempt(s) left.", (unsigned)pl_attempts_left());
        menu_notify("Parental Lock", msg, 0);
        s_pin_pos = 0; s_pin_len = 0;
        memset(s_pin_digits, '0', 4);
        s_dirty = 1;
        return;
    }

    /* Verified: pop PIN dialog and run the requested action. */
    pop_screen();
    switch (s_pin_purpose) {
    case PIN_PURPOSE_TUNE:
        pl_unlock_session(s_pin_arg);
        menu_close_all();
        if (s_ops.tune_channel) s_ops.tune_channel(s_pin_arg, 1);
        break;

    case PIN_PURPOSE_LOCK_TOGGLE:
        if (s_pin_arg >= 0 && s_pin_arg < (int)g_db.num_channels) {
            ce_set_locked(s_pin_arg, !(g_db.channels[s_pin_arg].flags & CH_FLAG_LOCKED));
            after_db_edit();
        }
        break;

    case PIN_PURPOSE_SET_PIN:
        s_pin_stage = 1;
        s_pin_pos = 0; s_pin_len = 0;
        memset(s_pin_digits, '0', 4);
        open_pin(PIN_PURPOSE_SET_PIN, 0);
        break;

    case PIN_PURPOSE_CONFIRM:
        s_confirm_act = s_pend_confirm_act;
        s_confirm_arg = s_pend_confirm_arg;
        copy_str(s_confirm_title, sizeof s_confirm_title, s_pend_title);
        copy_str(s_confirm_l1, sizeof s_confirm_l1, s_pend_l1);
        copy_str(s_confirm_l2, sizeof s_confirm_l2, s_pend_l2);
        push_screen(UI_SCR_CONFIRM);
        cur()->sel = 1;
        break;

    default:
        break;
    }
}

static void pin_key(uint16_t key)
{
    if (key == KEY_EXIT) { pop_screen(); return; }
    if (key >= KEY_0 && key <= KEY_9) {
        s_pin_digits[s_pin_pos] = (char)('0' + (key - KEY_0));
        s_pin_len = (s_pin_pos + 1 > s_pin_len) ? s_pin_pos + 1 : s_pin_len;
        if (s_pin_pos == 3) { s_dirty = 1; pin_submit(); return; }
        s_pin_pos++;
        s_dirty = 1;
        return;
    }
    switch (key) {
    case KEY_UP:
        s_pin_digits[s_pin_pos] = (char)((s_pin_digits[s_pin_pos] == '9') ? '0' : s_pin_digits[s_pin_pos] + 1);
        if (s_pin_len <= s_pin_pos) s_pin_len = s_pin_pos + 1;
        s_dirty = 1;
        break;
    case KEY_DOWN:
        s_pin_digits[s_pin_pos] = (char)((s_pin_digits[s_pin_pos] == '0') ? '9' : s_pin_digits[s_pin_pos] - 1);
        if (s_pin_len <= s_pin_pos) s_pin_len = s_pin_pos + 1;
        s_dirty = 1;
        break;
    case KEY_LEFT:
        s_pin_pos = (s_pin_pos + 3) % 4; s_dirty = 1; break;
    case KEY_RIGHT:
        s_pin_pos = (s_pin_pos + 1) % 4; s_dirty = 1; break;
    case KEY_OK:
        if (s_pin_pos < 3) {
            s_pin_pos++;
            if (s_pin_len < s_pin_pos) s_pin_len = s_pin_pos;
            s_dirty = 1;
        } else {
            pin_submit();
        }
        break;
    default:
        break;
    }
}

static void draw_pin(void)
{
    const osdg_theme_t *t = osdg_theme();
    int is_new = (s_pin_purpose == PIN_PURPOSE_SET_PIN && s_pin_stage == 1);
    const char *title = is_new ? "Set New PIN" : "Enter PIN";
    const char *hint;
    switch (s_pin_purpose) {
    case PIN_PURPOSE_TUNE:        hint = "Channel is parental-locked."; break;
    case PIN_PURPOSE_LOCK_TOGGLE: hint = "Verify PIN to change channel lock."; break;
    case PIN_PURPOSE_SET_PIN:     hint = is_new ? "Choose 4 digits (0000 disables lock)." : "Verify current PIN first."; break;
    default:                      hint = "Protected operation - PIN required."; break;
    }

    osd_clear(COLOR_TRANSPARENT);
    int wx = 110, wy = 170, ww = 500, wh = 238;
    osdg_rect_t body = osdg_window(wx, wy, ww, wh, title, "SECURE");
    osdg_fill(wx + 16, wy + 44, 4, body.h - 34, t->accent);

    osdg_text_clipped(wx + 28, body.y + 12, ww - 56, hint, t->text, 0, 0);
    osdg_text_clipped(wx + 28, body.y + 36, ww - 56,
                      is_new ? "New 4-digit PIN:" : "Current 4-digit PIN:", t->text_dim, 0, 0);

    int y = body.y + 60;
    int box_w = 52, box_h = 50, gap = 16;
    int total_w = 4 * box_w + 3 * gap;
    int x0 = OSD_W / 2 - total_w / 2;
    for (int i = 0; i < 4; i++) {
        int x = x0 + i * (box_w + gap);
        int active = (i == s_pin_pos);
        osdg_round_fill(x, y, box_w, box_h, 6, active ? t->select_bot : t->panel_alt);
        osdg_round_border(x, y, box_w, box_h, 6, active ? t->warn : t->border);
        if (active) osdg_round_border(x + 1, y + 1, box_w - 2, box_h - 2, 5, t->warn);
        if (i < s_pin_len)
            osdg_text_scaled(x + box_w / 2 - 12, y + 9, 3, 2, "*", t->text, 0, 0);
    }
    static const osdg_keyhint_t kh[] = {
        { "UP/DN", "Digit", 0 }, { "L/R", "Move", 0 },
        { "OK", "Next", COLOR_GREEN }, { "EXIT", "Cancel", COLOR_RED },
    };
    osdg_keybar(wx + 2, wy + wh - 38, ww - 4, 36, kh, 4);
}

/* --- Keyboard helpers ------------------------------------------------------ */

static void open_keyboard(int purpose, int target, const char *initial, int max_len,
                          int shift, int masked)
{
    s_kb_purpose = purpose;
    s_kb_target = target;
    s_kb_max = clampi(max_len, 1, (int)sizeof s_kb_buf - 1);
    copy_str(s_kb_buf, sizeof s_kb_buf, initial ? initial : "");
    if ((int)strlen(s_kb_buf) > s_kb_max) s_kb_buf[s_kb_max] = '\0';
    s_kb_len = (int)strlen(s_kb_buf);
    s_kb_cell = 0;
    s_kb_shift = shift;
    s_kb_masked = masked;
    push_screen(UI_SCR_KEYBOARD);
}

static void keyboard_commit(void)
{
    if (s_kb_purpose == KB_PURPOSE_RENAME) {
        int idx = s_kb_target;
        pop_screen();
        if (ce_rename(idx, s_kb_buf) == 0) {
            after_db_edit();
            menu_notify("Rename Channel", "Channel name updated.", s_kb_buf);
        } else {
            menu_notify("Rename Channel", "Rename failed.", 0);
        }
    } else if (s_kb_purpose == KB_PURPOSE_WIFI) {
        char ssid[33];
        copy_str(ssid, sizeof ssid, s_wifi.chosen_ssid);
        char pass[WIFI_PASS_LEN];
        copy_str(pass, sizeof pass, s_kb_buf);
        pop_screen();
        wifi_begin_connect(ssid, pass);
    }
}

static void keyboard_key(uint16_t key)
{
    if (key == KEY_EXIT) { pop_screen(); return; }
    if (key == KEY_RED) {
        if (s_kb_len > 0) s_kb_buf[--s_kb_len] = '\0';
        s_dirty = 1; return;
    }
    if (key == KEY_GREEN) { s_kb_shift = !s_kb_shift; s_dirty = 1; return; }

    if (s_kb_cell < OSDG_KB_CELLS) {
        int row = s_kb_cell / OSDG_KB_COLS;
        int col = s_kb_cell % OSDG_KB_COLS;
        switch (key) {
        case KEY_LEFT:  s_kb_cell = row * OSDG_KB_COLS + wrapi(col - 1, OSDG_KB_COLS); break;
        case KEY_RIGHT: s_kb_cell = row * OSDG_KB_COLS + wrapi(col + 1, OSDG_KB_COLS); break;
        case KEY_UP:
            s_kb_cell = (row == 0) ? (3 * OSDG_KB_COLS + col) : ((row - 1) * OSDG_KB_COLS + col);
            break;
        case KEY_DOWN:
            if (row < 3) s_kb_cell = (row + 1) * OSDG_KB_COLS + col;
            else s_kb_cell = OSDG_KB_CELLS + ((col < 4) ? 0 : (col < 7) ? 1 : (col < 10) ? 2 : 3);
            break;
        case KEY_OK:
            if (s_kb_len < s_kb_max) {
                s_kb_buf[s_kb_len++] = osdg_kb_char(s_kb_cell, s_kb_shift);
                s_kb_buf[s_kb_len] = '\0';
            }
            break;
        default: return;
        }
    } else {
        int act = s_kb_cell - OSDG_KB_CELLS;
        switch (key) {
        case KEY_LEFT:  act = wrapi(act - 1, OSDG_KB_ACTIONS); s_kb_cell = OSDG_KB_CELLS + act; break;
        case KEY_RIGHT: act = wrapi(act + 1, OSDG_KB_ACTIONS); s_kb_cell = OSDG_KB_CELLS + act; break;
        case KEY_UP:
            s_kb_cell = 3 * OSDG_KB_COLS + ((act == 0) ? 2 : (act == 1) ? 5 : (act == 2) ? 8 : 11);
            break;
        case KEY_DOWN:  s_kb_cell = act * 3; break;
        case KEY_OK:
            if (act == 0) { if (s_kb_len > 0) s_kb_buf[--s_kb_len] = '\0'; }
            else if (act == 1) { s_kb_len = 0; s_kb_buf[0] = '\0'; }
            else if (act == 2) { s_kb_shift = !s_kb_shift; }
            else { keyboard_commit(); return; }
            break;
        default: return;
        }
    }
    s_dirty = 1;
}

/* --- Sort helpers (stable insertion sort, no scratch buffer) --------------- */

/* Bounded case-insensitive compare: safe on packed char[CH_NAME_LEN] names
 * that fill every byte without a NUL terminator. */
static int ci_ncmp(const char *a, const char *b, size_t max_n)
{
    for (size_t i = 0; i < max_n; i++, a++, b++) {
        unsigned char ca = (unsigned char)*a, cb = (unsigned char)*b;
        if (ca >= 'a' && ca <= 'z') ca = (unsigned char)(ca - 'a' + 'A');
        if (cb >= 'a' && cb <= 'z') cb = (unsigned char)(cb - 'a' + 'A');
        if (ca != cb || ca == 0) return (int)ca - (int)cb;
    }
    return 0;
}

static int ci_cmp(const channel_record_t *a, const channel_record_t *b)
{
    return ci_ncmp(a->name, b->name, CH_NAME_LEN);
}

static void stable_sort_channels(int mode)
{
    /* mode: 0 = TP/SID (db_sort_channels), 1 = A..Z, 2 = Z..A,
     *       3 = favorites first then A..Z, 4 = FTA first then A..Z. */
    if (mode == 0) { db_sort_channels(); return; }
    for (uint16_t i = 1; i < g_db.num_channels; i++) {
        channel_record_t key = g_db.channels[i];
        uint16_t j = i;
        while (j > 0) {
            const channel_record_t *p = &g_db.channels[j - 1];
            int cmp = 0;
            if (mode == 1) cmp = ci_cmp(p, &key);
            else if (mode == 2) cmp = -ci_cmp(p, &key);
            else if (mode == 3) {
                int pf = (p->flags & CH_FLAG_FAVORITE) ? 0 : 1;
                int kf = (key.flags & CH_FLAG_FAVORITE) ? 0 : 1;
                cmp = (pf != kf) ? (pf - kf) : ci_cmp(p, &key);
            } else {
                int ps = (p->flags & CH_FLAG_SCRAMBLED) ? 1 : 0;
                int ks = (key.flags & CH_FLAG_SCRAMBLED) ? 1 : 0;
                cmp = (ps != ks) ? (ps - ks) : ci_cmp(p, &key);
            }
            if (cmp <= 0) break;
            g_db.channels[j] = g_db.channels[j - 1];
            j--;
        }
        g_db.channels[j] = key;
    }
}

/* --- Screen row tables ----------------------------------------------------- */

static const char *const k_install_rows[3] = {
    "Satellite Search", "Transponder (TP) List", "DiSEqC / LNB Config"
};
static const char *const k_setup_rows[7] = {
    "Edit Channels", "Favorites", "Sort Channels", "FTA View Filter",
    "Delete All Channels", "Parental Lock / PIN", "Factory Reset"
};
static const char *const k_network_rows[4] = {
    "IP Configuration", "Ping / Reachability Test", "WiFi Setup", "Web Control & SAT>IP Info"
};
static const char *const k_usb_rows[2] = {
    "Backup & Restore", "Upgrade from USB (.bin)"
};
static const char *const k_usb_backup_rows[3] = {
    "Export Channel DB -> USERDB.BIN",
    "Backup Firmware  -> AMSBACKUP.BIN",
    "Restore Channel DB <- USERDB.BIN",
};
static const char *const k_ch_action_rows[8] = {
    "Watch This Channel", "Rename Channel", "Move Up", "Move Down",
    "Favorite", "Parental Lock", "Radio Service", "Delete Channel"
};
static const char *const k_sort_rows[6] = {
    "Sort by Transponder / SID", "Sort A -> Z (Name)", "Sort Z -> A (Name)",
    "Favorites First", "Free-to-Air First", "Purge Scrambled Channels"
};
static const char *const k_lnb_names[4] = {
    "C-Band 5150", "Universal 9750/10600", "Single Ku 10750", "Single Ku 11300"
};

/* Returns row count for list-driven screens. */
static int screen_row_count(ui_screen_t id)
{
    switch (id) {
    case UI_SCR_INSTALL:     return 3;
    case UI_SCR_SAT_SEARCH:  return 6;
    case UI_SCR_TP_LIST:     return s_tp_count + 1;         /* row 0 = Add TP */
    case UI_SCR_TP_EDIT:     return 7;
    case UI_SCR_DISEQC:      return 6;
    case UI_SCR_SETUP_CH:    return 7;
    case UI_SCR_CH_EDIT:     return (int)g_db.num_channels ? (int)g_db.num_channels : 1;
    case UI_SCR_CH_ACTION:   return 8;
    case UI_SCR_FAVORITES:   return (int)g_db.num_channels + 1;
    case UI_SCR_CH_SORT:     return 6;
    case UI_SCR_NETWORK:     return 4;
    case UI_SCR_NET_PING:    return 5;
    case UI_SCR_NET_WIFI:    return s_wifi.count + 1;       /* row 0 = Rescan */
    case UI_SCR_NET_WEB:     return 1;
    case UI_SCR_USB:         return 2;
    case UI_SCR_USB_BACKUP:  return 3;
    case UI_SCR_USB_UPGRADE: return 4;
    case UI_SCR_CH_LIST:     return s_chlist_count ? s_chlist_count : 1;
    default:                 return 0;
    }
}

static int row_editable(ui_screen_t id, int row)
{
    switch (id) {
    case UI_SCR_SAT_SEARCH:  return row < 5;
    case UI_SCR_TP_EDIT:     return row < 4;
    case UI_SCR_DISEQC:      return row < 5;
    case UI_SCR_SETUP_CH:    return row == 3;
    case UI_SCR_NET_PING:    return row < 4;
    case UI_SCR_USB_UPGRADE: return row == 1;
    default:                 return 0;
    }
}

/* Snapshot/restore integer-backed edit state for EXIT-cancel. */
static int read_edit_value(ui_screen_t id, int row)
{
    switch (id) {
    case UI_SCR_SAT_SEARCH:
        switch (row) {
        case 0: return s_cfg_sat;
        case 1: return s_cfg_blind;
        case 2: return g_db.scan_fta_only ? 1 : 0;
        case 3: return s_cfg_pol;
        case 4: return s_cfg_sr;
        default: return 0;
        }
    case UI_SCR_TP_EDIT:
        switch (row) {
        case 0: return s_tp_work.freq_mhz;
        case 1: return s_tp_work.sym_ksps;
        case 2: return s_tp_work.pol;
        case 3: return s_tp_work.dvbs2;
        default: return 0;
        }
    case UI_SCR_DISEQC:
        switch (row) {
        case 0: return s_diseqc_sat;
        case 1: return s_lnb_preset;
        case 2: return s_sat_work.diseqc_port;
        case 3: return s_tone_mode;
        case 4: return s_lnb_on;
        default: return 0;
        }
    case UI_SCR_SETUP_CH:    return g_db.scan_fta_only ? 1 : 0;
    case UI_SCR_NET_PING:    return (row < 4) ? s_ping_ip[row] : 0;
    case UI_SCR_USB_UPGRADE: return (int)s_ota_part;
    default:                 return 0;
    }
}

static void write_edit_value(ui_screen_t id, int row, int v)
{
    switch (id) {
    case UI_SCR_SAT_SEARCH:
        switch (row) {
        case 0: s_cfg_sat = v; break;
        case 1: s_cfg_blind = v; break;
        case 2: g_db.scan_fta_only = (uint8_t)(v ? 1 : 0); break;
        case 3: s_cfg_pol = v; break;
        case 4: s_cfg_sr = v; break;
        default: break;
        }
        break;
    case UI_SCR_TP_EDIT:
        switch (row) {
        case 0: s_tp_work.freq_mhz = (uint16_t)v; break;
        case 1: s_tp_work.sym_ksps = (uint16_t)v; break;
        case 2: s_tp_work.pol = (uint8_t)v; break;
        case 3: s_tp_work.dvbs2 = (uint8_t)v; break;
        default: break;
        }
        break;
    case UI_SCR_DISEQC:
        switch (row) {
        case 0: load_diseqc_work(v); break;
        case 1: s_lnb_preset = v; apply_lnb_preset(); break;
        case 2: s_sat_work.diseqc_port = (uint8_t)v; break;
        case 3:
            s_tone_mode = v;
            if (v == 1) s_sat_work.flags |= SAT_FLAG_22K;
            else if (v == 2) s_sat_work.flags &= (uint8_t)~SAT_FLAG_22K;
            else apply_lnb_preset();
            break;
        case 4: s_lnb_on = v; break;
        default: break;
        }
        break;
    case UI_SCR_SETUP_CH:
        g_db.scan_fta_only = (uint8_t)(v ? 1 : 0);
        if (s_ops.rebuild_filter) s_ops.rebuild_filter();
        break;
    case UI_SCR_NET_PING:
        if (row < 4) s_ping_ip[row] = (uint8_t)v;
        break;
    case UI_SCR_USB_UPGRADE:
        s_ota_part = (ota_part_t)v;
        break;
    default:
        break;
    }
}

static void adjust_value(int dir, int coarse)
{
    menu_frame_t *f = cur();
    int row = f->sel;
    int v = read_edit_value(f->id, row);
    int step = coarse ? 10 : 1;

    switch (f->id) {
    case UI_SCR_SAT_SEARCH:
        if (row == 0) v = wrapi(v + dir, (int)g_db.num_sats);
        else if (row == 1 || row == 2) v = wrapi(v + dir, 2);
        else if (row == 3) v = wrapi(v + dir, 3);
        else if (row == 4) v = clampi(v + dir * (coarse ? 5000 : 500), 1000, 45000);
        break;
    case UI_SCR_TP_EDIT:
        if (row == 0) v = clampi(v + dir * (coarse ? 50 : 1), 3000, 13200);
        else if (row == 1) v = clampi(v + dir * (coarse ? 1000 : 100), 1000, 45000);
        else v = wrapi(v + dir, 2);
        break;
    case UI_SCR_DISEQC:
        if (row == 0) v = wrapi(v + dir, (int)g_db.num_sats);
        else if (row == 1) v = wrapi(v + dir, 4);
        else if (row == 2) v = wrapi(v + dir, 4);
        else if (row == 3) v = wrapi(v + dir, 3);
        else v = wrapi(v + dir, 2);
        break;
    case UI_SCR_SETUP_CH:
        v = wrapi(v + dir, 2);
        break;
    case UI_SCR_NET_PING:
        v = clampi(v + dir * step, 0, 255);
        break;
    case UI_SCR_USB_UPGRADE:
        v = wrapi(v + dir, 3);
        break;
    default:
        return;
    }
    write_edit_value(f->id, row, v);
    s_dirty = 1;
}

/* --- Row text builder ------------------------------------------------------ */

static void ch_name_safe(int idx, char *out, size_t cap)
{
    if (idx < 0 || idx >= (int)g_db.num_channels) { copy_str(out, cap, "?"); return; }
    size_t n = 0;
    while (n < CH_NAME_LEN && g_db.channels[idx].name[n]) n++;
    if (n >= cap) n = cap - 1;
    memcpy(out, g_db.channels[idx].name, n);
    out[n] = '\0';
    if (!out[0]) copy_str(out, cap, "(unnamed)");
}

static row_desc_t build_row(int row, char *valbuf, size_t cap)
{
    ui_screen_t id = cur()->id;
    row_desc_t d = { 0, 0, 0, row_editable(id, row) };
    static char s_label[72];       /* single-threaded: consumed before next row */

    switch (id) {
    case UI_SCR_INSTALL:
        d.label = k_install_rows[row]; d.has_sub = 1;
        if (row == 1) snprintf(valbuf, cap, "%u TPs", (unsigned)g_db.num_tps);
        break;

    case UI_SCR_SAT_SEARCH:
        switch (row) {
        case 0: d.label = "Satellite"; sat_label(s_cfg_sat, valbuf, cap); break;
        case 1: d.label = "Search Mode"; d.value = s_cfg_blind ? "Blind Scan" : "TP List Scan"; break;
        case 2: d.label = "Channels"; d.value = g_db.scan_fta_only ? "FTA Only" : "All (FTA + Scrambled)"; break;
        case 3: d.label = "Polarization";
                d.value = (s_cfg_pol == 0) ? "H + V" : (s_cfg_pol == 1) ? "Horizontal" : "Vertical"; break;
        case 4: d.label = "Blind Probe SR (ksps)"; snprintf(valbuf, cap, "%d", s_cfg_sr); break;
        case 5: d.label = "[ Start Search ]"; break;
        default: break;
        }
        break;

    case UI_SCR_TP_LIST:
        if (row == 0) { d.label = "[ + Add Transponder ]"; break; }
        if (row - 1 < s_tp_count) {
            const tp_record_t *tp = &g_db.tps[s_tp_map[row - 1]];
            snprintf(s_label, sizeof s_label, "%5u %c  %5u ksps", (unsigned)tp->freq_mhz,
                     tp->pol ? 'V' : 'H', (unsigned)tp->sym_ksps);
            d.label = s_label;
            snprintf(valbuf, cap, "DVB-%s%s", tp->dvbs2 ? "S2" : "S",
                     (tp->flags & TP_FLAG_LOCKED) ? " LOCK" : "");
            d.has_sub = 1;
        }
        break;

    case UI_SCR_TP_EDIT:
        switch (row) {
        case 0: d.label = "Downlink Freq (MHz)"; snprintf(valbuf, cap, "%u", (unsigned)s_tp_work.freq_mhz); break;
        case 1: d.label = "Symbol Rate (ksps)"; snprintf(valbuf, cap, "%u", (unsigned)s_tp_work.sym_ksps); break;
        case 2: d.label = "Polarization"; d.value = s_tp_work.pol ? "Vertical" : "Horizontal"; break;
        case 3: d.label = "Modulation Standard"; d.value = s_tp_work.dvbs2 ? "DVB-S2" : "DVB-S"; break;
        case 4: d.label = "[ Save & Test Lock ]"; break;
        case 5: d.label = "[ Save ]"; break;
        case 6: d.label = "[ Delete Transponder ]"; break;
        default: break;
        }
        break;

    case UI_SCR_DISEQC:
        switch (row) {
        case 0: d.label = "Satellite"; sat_label(s_diseqc_sat, valbuf, cap); break;
        case 1: d.label = "LNB Type"; d.value = k_lnb_names[s_lnb_preset]; break;
        case 2: d.label = "DiSEqC 1.0 Switch"; snprintf(valbuf, cap, "Port %u", (unsigned)s_sat_work.diseqc_port + 1u); break;
        case 3: d.label = "22 kHz Tone";
                d.value = (s_tone_mode == 0) ? "Auto (by band)" : (s_tone_mode == 1) ? "On" : "Off"; break;
        case 4: d.label = "LNB Power"; d.value = s_lnb_on ? "On (13/18V)" : "Off"; break;
        case 5: d.label = "[ Apply & Send DiSEqC Burst ]"; break;
        default: break;
        }
        break;

    case UI_SCR_SETUP_CH:
        d.label = k_setup_rows[row];
        if (row < 3 || row == 5) d.has_sub = 1;
        if (row == 0) snprintf(valbuf, cap, "%u ch", (unsigned)g_db.num_channels);
        if (row == 3) d.value = g_db.scan_fta_only ? "FTA Only" : "Show All";
        if (row == 5) d.value = pl_enabled() ? "PIN Set" : "Disabled (0000)";
        break;

    case UI_SCR_CH_EDIT:
        if (g_db.num_channels == 0) { d.label = "[ Run Satellite Search ]"; d.has_sub = 1; break; }
        {
            const channel_record_t *c = &g_db.channels[row];
            char nm[CH_NAME_LEN + 1];
            ch_name_safe(row, nm, sizeof nm);
            snprintf(s_label, sizeof s_label, "%4d  %s", row + 1, nm);
            d.label = s_label;
            snprintf(valbuf, cap, "%c%c%c",
                     (c->flags & CH_FLAG_FAVORITE) ? 'F' : '-',
                     (c->flags & CH_FLAG_LOCKED) ? 'L' : '-',
                     (c->flags & CH_FLAG_SCRAMBLED) ? '$' : ' ');
            d.has_sub = 1;
        }
        break;

    case UI_SCR_CH_ACTION:
        d.label = k_ch_action_rows[row];
        if (s_ch_target >= 0 && s_ch_target < (int)g_db.num_channels) {
            uint8_t fl = g_db.channels[s_ch_target].flags;
            if (row == 4) d.value = (fl & CH_FLAG_FAVORITE) ? "On" : "Off";
            if (row == 5) d.value = (fl & CH_FLAG_LOCKED) ? "Locked" : "Unlocked";
            if (row == 6) d.value = (fl & CH_FLAG_RADIO) ? "Radio" : "TV";
        }
        break;

    case UI_SCR_FAVORITES:
        if (row == 0) { d.label = "[ Renumber Favorites 1..N ]"; break; }
        {
            int idx = row - 1;
            if (idx < (int)g_db.num_channels) {
                const channel_record_t *c = &g_db.channels[idx];
                char nm[CH_NAME_LEN + 1];
                ch_name_safe(idx, nm, sizeof nm);
                snprintf(s_label, sizeof s_label, "[%c] %4d  %s",
                         (c->flags & CH_FLAG_FAVORITE) ? 'x' : ' ', idx + 1, nm);
                d.label = s_label;
                if (c->flags & CH_FLAG_FAVORITE)
                    snprintf(valbuf, cap, "FAV %u", (unsigned)c->fav_no);
            }
        }
        break;

    case UI_SCR_CH_SORT:
        d.label = k_sort_rows[row];
        break;

    case UI_SCR_NETWORK:
        d.label = k_network_rows[row]; d.has_sub = 1;
        if (row == 2) d.value = (g_db.flags & DB_FLAG_WIFI_ON) ? (const char *)g_db.wifi_ssid : 0;
        break;

    case UI_SCR_NET_PING:
        if (row < 4) {
            snprintf(s_label, sizeof s_label, "Target IP octet %d", row + 1);
            d.label = s_label;
            snprintf(valbuf, cap, "%u", (unsigned)s_ping_ip[row]);
        } else {
            d.label = s_ping_running ? "[ Stop Test ]" : "[ Start Test (4 probes) ]";
        }
        break;

    case UI_SCR_NET_WIFI:
        if (row == 0) { d.label = "[ Rescan Wireless Networks ]"; break; }
        if (row - 1 < s_wifi.count) {
            const net_ap_t *ap = &s_wifi.aps[row - 1];
            d.label = ap->ssid[0] ? ap->ssid : "(hidden SSID)";
            snprintf(valbuf, cap, "%s %d dBm", ap->secure ? "WPA" : "Open",
                     ap->rssi_dbm ? -(int)ap->rssi_dbm : 0);
        }
        break;

    case UI_SCR_NET_WEB:
        d.label = g_sat2ip.running ? "[ Stop SAT>IP Server ]" : "[ Start SAT>IP Server ]";
        break;

    case UI_SCR_USB:
        d.label = k_usb_rows[row]; d.has_sub = 1;
        break;

    case UI_SCR_USB_BACKUP:
        d.label = k_usb_backup_rows[row];
        break;

    case UI_SCR_USB_UPGRADE:
        switch (row) {
        case 0: d.label = "Image File"; d.value = "FIRMWARE.BIN"; break;
        case 1: d.label = "Target Partition"; d.value = ota_part_name(s_ota_part); break;
        case 2: d.label = "[ Re-validate Image ]"; break;
        case 3: d.label = (s_ota_valid == 0) ? "[ Start Upgrade ]" : "[ Start Upgrade - invalid image ]"; break;
        default: break;
        }
        break;

    case UI_SCR_CH_LIST:
        if (s_chlist_count == 0) { d.label = "(No channels stored)"; break; }
        if (row < s_chlist_count) {
            int idx = s_chlist_map[row];
            char nm[CH_NAME_LEN + 1];
            ch_name_safe(idx, nm, sizeof nm);
            int cur_ch = s_ops.current_channel ? s_ops.current_channel() : -1;
            snprintf(s_label, sizeof s_label, "%4d  %s", idx + 1, nm);
            d.label = s_label;
            size_t pos = 0;
            if (idx == cur_ch) {
                copy_str(valbuf, cap, "PLAYING");
                pos = strlen(valbuf);
            }
            if ((g_db.channels[idx].flags & CH_FLAG_FAVORITE) && pos + 3 < cap)
                snprintf(valbuf + pos, cap - pos, "%s*", pos ? " " : "");
        }
        break;

    default:
        break;
    }
    return d;
}

/* --- TP save & DiSEqC apply actions --------------------------------------- */

static int tp_save_work(void)
{
    if (s_tp_work.freq_mhz < 3000u || s_tp_work.sym_ksps < 1000u) {
        copy_str(s_tp_status, sizeof s_tp_status, "Out of range: freq >= 3000, SR >= 1000");
        return -1;
    }
    int dup = db_find_tp(s_tp_work.sat_idx, s_tp_work.freq_mhz, s_tp_work.pol);
    if (dup >= 0 && dup != s_tp_edit_idx) {
        copy_str(s_tp_status, sizeof s_tp_status, "Duplicate TP (same freq & pol on satellite)");
        return -2;
    }
    if (s_tp_edit_idx >= 0 && s_tp_edit_idx < (int)g_db.num_tps) {
        g_db.tps[s_tp_edit_idx] = s_tp_work;
        after_db_edit();
        copy_str(s_tp_status, sizeof s_tp_status, "Saved to database.");
        return 0;
    }
    copy_str(s_tp_status, sizeof s_tp_status, "Invalid TP slot");
    return -3;
}

static void tp_test_lock(void)
{
    const sat_record_t *sat = &g_db.sats[s_tp_work.sat_idx];
    (void)diseqc_set_port10(sat->diseqc_port, 1);
    tp_params_t p = {
        .freq_khz = (uint32_t)s_tp_work.freq_mhz * 1000u,
        .symbol_ksps = s_tp_work.sym_ksps,
        .pol = s_tp_work.pol,
        .dvbs2 = s_tp_work.dvbs2,
        .lo_sel = (sat->lo_high_mhz > sat->lo_low_mhz && sat->lo_low_mhz >= 8000u &&
                   s_tp_work.freq_mhz >= 11700u) ? 1 : 0,
    };
    tuner_status_t st;
    tuner_status(&st);
    if (tuner_tune(&p, 600) == 0) {
        tuner_status(&st);
        snprintf(s_tp_status, sizeof s_tp_status, "LOCKED: SNR %d.%d dB, AGC %u%%",
                 st.snr_db_x10 / 10, st.snr_db_x10 % 10, (unsigned)st.agc_pct);
    } else {
        copy_str(s_tp_status, sizeof s_tp_status, "Saved. No lock (check dish/DiSEqC/cable).");
    }
}

static void diseqc_apply_now(void)
{
    if (s_diseqc_sat < 0 || s_diseqc_sat >= (int)g_db.num_sats) return;
    apply_lnb_preset();
    if (s_tone_mode == 1) s_sat_work.flags |= SAT_FLAG_22K;
    else if (s_tone_mode == 2) s_sat_work.flags &= (uint8_t)~SAT_FLAG_22K;

    g_db.sats[s_diseqc_sat] = s_sat_work;
    tuner_set_lnb_power((uint8_t)(s_lnb_on ? 1 : 0));
    int r = diseqc_set_port10(s_sat_work.diseqc_port, 1);
    if (s_tone_mode == 1) (void)diseqc_set_tone(1);
    else if (s_tone_mode == 2) (void)diseqc_set_tone(0);
    if (s_ops.save_db) s_ops.save_db();
    if (r == 0)
        snprintf(s_diseqc_status, sizeof s_diseqc_status, "Saved. Sent DiSEqC 1.0 Port %u burst.",
                 (unsigned)s_sat_work.diseqc_port + 1u);
    else
        snprintf(s_diseqc_status, sizeof s_diseqc_status, "Saved. Burst returned error %d.", r);
}

/* --- OK activation on list rows ------------------------------------------- */

static void start_search_now(void)
{
    if (g_db.num_sats == 0) { menu_notify("Satellite Search", "No satellites configured.", 0); return; }
    s_cfg_sat = clampi(s_cfg_sat, 0, (int)g_db.num_sats - 1);
    int r = scan_begin(&s_scan, (uint8_t)s_cfg_sat, s_cfg_blind, g_db.scan_fta_only);
    if (r != 0) {
        menu_notify("Satellite Search", "No transponders stored for this satellite.",
                    "Add TPs in TP List or choose Blind Scan.");
        return;
    }
    scan_configure(&s_scan, (uint32_t)s_cfg_sr, s_cfg_pol);
    s_scan_done = 0;
    s_next_scan_step = s_now;
    push_screen(UI_SCR_SCAN_PROGRESS);
}

static void activate_row(void)
{
    menu_frame_t *f = cur();
    ui_screen_t id = f->id;
    int row = f->sel;

    if (row_editable(id, row)) {
        if (!f->edit) { f->saved = read_edit_value(id, row); f->edit = 1; }
        else          { f->edit = 0; }
        s_dirty = 1;
        return;
    }

    switch (id) {
    case UI_SCR_INSTALL:
        if (row == 0) push_screen(UI_SCR_SAT_SEARCH);
        else if (row == 1) { rebuild_tp_map(); push_screen(UI_SCR_TP_LIST); }
        else if (row == 2) {
            if (g_db.num_sats == 0) menu_notify("DiSEqC", "No satellites in database.", 0);
            else { load_diseqc_work(s_cfg_sat); push_screen(UI_SCR_DISEQC); }
        }
        break;

    case UI_SCR_SAT_SEARCH:
        if (row == 5) start_search_now();
        break;

    case UI_SCR_TP_LIST:
        if (row == 0) {
            if (g_db.num_tps >= MAX_TPS) { menu_notify("TP List", "TP table full (256).", 0); break; }
            const sat_record_t *sat = &g_db.sats[s_cfg_sat];
            uint16_t f = (sat->lo_low_mhz >= 8000u) ? 11000u : 3727u;
            while (db_find_tp((uint8_t)s_cfg_sat, f, 0) >= 0 && f < 12700u) f++;
            int idx = db_add_tp((uint8_t)s_cfg_sat, f, 27500, 0, 1);
            if (idx < 0) { menu_notify("TP List", "Could not add transponder.", 0); break; }
            s_tp_edit_idx = idx;
            s_tp_work = g_db.tps[idx];
            s_tp_status[0] = '\0';
            rebuild_tp_map();
            push_screen(UI_SCR_TP_EDIT);
        } else if (row - 1 < s_tp_count) {
            s_tp_edit_idx = s_tp_map[row - 1];
            s_tp_work = g_db.tps[s_tp_edit_idx];
            s_tp_status[0] = '\0';
            push_screen(UI_SCR_TP_EDIT);
        }
        break;

    case UI_SCR_TP_EDIT:
        if (row == 4) { if (tp_save_work() == 0) tp_test_lock(); s_dirty = 1; }
        else if (row == 5) { if (tp_save_work() == 0) pop_screen(); s_dirty = 1; }
        else if (row == 6) {
            int used = 0;
            for (uint16_t i = 0; i < g_db.num_channels; i++)
                if (g_db.channels[i].tp_idx == (uint16_t)s_tp_edit_idx) used++;
            if (used > 0) {
                snprintf(s_tp_status, sizeof s_tp_status, "In use by %d channel(s) - not deleted.", used);
                s_dirty = 1;
            } else {
                ask_confirm(CONFIRM_TP_DELETE, s_tp_edit_idx, "Delete Transponder",
                            "Remove this transponder from the list?", "Default is NO.");
            }
        }
        break;

    case UI_SCR_DISEQC:
        if (row == 5) { diseqc_apply_now(); s_dirty = 1; }
        break;

    case UI_SCR_SETUP_CH:
        if (row == 0) push_screen(UI_SCR_CH_EDIT);
        else if (row == 1) push_screen(UI_SCR_FAVORITES);
        else if (row == 2) push_screen(UI_SCR_CH_SORT);
        else if (row == 4) {
            if (g_db.num_channels == 0) menu_notify("Setup Channel", "Channel list is already empty.", 0);
            else ask_confirm(CONFIRM_CH_DELETE_ALL, 0, "Delete All Channels",
                             "Erase every channel from the database?", "Transponders and satellites are kept.");
        }
        else if (row == 5) open_pin(PIN_PURPOSE_SET_PIN, 0);
        else if (row == 6) ask_confirm(CONFIRM_FACTORY_RESET, 0, "Factory Reset",
                                       "Erase channels & settings to defaults?",
                                       "This cannot be undone. Default is NO.");
        break;

    case UI_SCR_CH_EDIT:
        if (g_db.num_channels == 0) { start_search_now(); break; }
        s_ch_target = row;
        push_screen(UI_SCR_CH_ACTION);
        break;

    case UI_SCR_CH_ACTION:
        if (s_ch_target < 0 || s_ch_target >= (int)g_db.num_channels) { pop_screen(); break; }
        switch (row) {
        case 0:
            if (s_ops.tune_channel) s_ops.tune_channel(s_ch_target, 1);
            menu_close_all();
            menu_show_tv_banner(TV_BANNER_MS);
            break;
        case 1: {
            char nm[CH_NAME_LEN + 1];
            ch_name_safe(s_ch_target, nm, sizeof nm);
            open_keyboard(KB_PURPOSE_RENAME, s_ch_target, nm, CH_NAME_LEN - 1, 1, 0);
            break;
        }
        case 2:
            if (s_ch_target > 0) { ce_swap(s_ch_target, s_ch_target - 1); s_ch_target--; after_db_edit(); }
            break;
        case 3:
            if (s_ch_target + 1 < (int)g_db.num_channels) { ce_swap(s_ch_target, s_ch_target + 1); s_ch_target++; after_db_edit(); }
            break;
        case 4:
            ce_set_favorite(s_ch_target, !(g_db.channels[s_ch_target].flags & CH_FLAG_FAVORITE));
            after_db_edit();
            break;
        case 5:
            if (pl_enabled()) open_pin(PIN_PURPOSE_LOCK_TOGGLE, s_ch_target);
            else {
                ce_set_locked(s_ch_target, !(g_db.channels[s_ch_target].flags & CH_FLAG_LOCKED));
                after_db_edit();
            }
            break;
        case 6:
            ce_set_radio(s_ch_target, !(g_db.channels[s_ch_target].flags & CH_FLAG_RADIO));
            after_db_edit();
            break;
        case 7:
            ask_confirm(CONFIRM_CH_DELETE, s_ch_target, "Delete Channel",
                        "Remove this channel from the list?", "Default is NO.");
            break;
        default: break;
        }
        break;

    case UI_SCR_FAVORITES:
        if (row == 0) {
            uint8_t fav = 1;
            for (uint16_t i = 0; i < g_db.num_channels; i++) {
                if (g_db.channels[i].flags & CH_FLAG_FAVORITE) {
                    g_db.channels[i].fav_no = fav;
                    if (fav < 31) fav++;
                }
            }
            after_db_edit();
            menu_notify("Favorites", "Favorites renumbered sequentially.", 0);
        } else if (row - 1 < (int)g_db.num_channels) {
            int idx = row - 1;
            ce_set_favorite(idx, !(g_db.channels[idx].flags & CH_FLAG_FAVORITE));
            after_db_edit();
        }
        break;

    case UI_SCR_CH_SORT:
        if (row < 5) {
            stable_sort_channels(row);
            after_db_edit();
            menu_notify("Sort Channels", "Channels sorted and saved.", k_sort_rows[row]);
        } else {
            ask_confirm(CONFIRM_PURGE_SCRAMBLED, 0, "Purge Scrambled",
                        "Permanently delete all $ channels?", "Default is NO.");
        }
        break;

    case UI_SCR_NETWORK:
        if (row == 0) push_screen(UI_SCR_NET_IP);
        else if (row == 1) { ping_stop(); s_ping_status[0] = '\0'; s_ping_sent = s_ping_recv = 0; push_screen(UI_SCR_NET_PING); }
        else if (row == 2) {
            s_wifi_status[0] = '\0';
            wifiui_scan(&s_wifi);
            if (!net_lwip_ready())
                copy_str(s_wifi_status, sizeof s_wifi_status,
                         "No WiFi driver/stack bound (RT5370 + lwIP not in tree)");
            else if (s_wifi.count == 0)
                copy_str(s_wifi_status, sizeof s_wifi_status, "No networks found - select Rescan.");
            push_screen(UI_SCR_NET_WIFI);
        } else if (row == 3) push_screen(UI_SCR_NET_WEB);
        break;

    case UI_SCR_NET_PING:
        if (row == 4) { if (s_ping_running) ping_stop(); else ping_start(); s_dirty = 1; }
        break;

    case UI_SCR_NET_WIFI:
        if (row == 0) {
            wifiui_scan(&s_wifi);
            copy_str(s_wifi_status, sizeof s_wifi_status,
                     s_wifi.count ? "Scan complete." :
                     (net_lwip_ready() ? "No networks found." : "No WiFi adapter/stack bound."));
            s_dirty = 1;
        } else if (row - 1 < s_wifi.count) {
            int ap = row - 1;
            s_wifi.sel = ap;
            copy_str(s_wifi.chosen_ssid, sizeof s_wifi.chosen_ssid, s_wifi.aps[ap].ssid);
            const char *saved_pass = (strcmp((const char *)g_db.wifi_ssid, s_wifi.chosen_ssid) == 0)
                                   ? (const char *)g_db.wifi_pass : "";
            open_keyboard(KB_PURPOSE_WIFI, ap, saved_pass, WIFI_PASS_LEN - 1, 0,
                          s_wifi.aps[ap].secure ? 1 : 0);
        }
        break;

    case UI_SCR_NET_WEB:
        if (g_sat2ip.running) { sat2ip_stop(); menu_notify("SAT>IP", "SAT>IP server stopped.", 0); }
        else {
            int r = sat2ip_start();
            if (r == 0) menu_notify("SAT>IP", "SAT>IP server started (RTSP :554).", 0);
            else menu_notify("SAT>IP", "Cannot start server:", "network stack/link is offline.");
        }
        s_dirty = 1;
        break;

    case UI_SCR_USB:
        if (row == 0) { s_usb_status[0] = '\0'; s_usb_pct = -1; push_screen(UI_SCR_USB_BACKUP); }
        else { ota_validate_now(); push_screen(UI_SCR_USB_UPGRADE); }
        break;

    case UI_SCR_USB_BACKUP: {
        if (!usb_backup_available()) {
            menu_notify("USB Backup", "No USB storage detected.", "Insert a FAT32 USB drive and retry.");
            break;
        }
        if (row == 0) {
            ch455_show_text("SAVE");
            int r = usb_backup_export(0, s_now / 1000u);
            update_led_for_state();
            snprintf(s_usb_status, sizeof s_usb_status, "Export USERDB.BIN: %s (rc=%d)",
                     r == 0 ? "OK" : "FAILED", r);
            s_dirty = 1;
        } else if (row == 1) {
            copy_str(s_usb_status, sizeof s_usb_status, "Backing up maincode (3.5 MiB)...");
            s_usb_pct = 0;
            s_dirty = 1;
            ch455_show_text("SAVE");
            menu_render_if_dirty();
            int r = usb_backup_maincode();
            update_led_for_state();
            snprintf(s_usb_status, sizeof s_usb_status, "AMSBACKUP.BIN (maincode only): %s (rc=%d)",
                     r == 0 ? "OK" : "FAILED", r);
            s_dirty = 1;
        } else if (row == 2) {
            int r = usb_backup_check(0);
            if (r != 0) {
                snprintf(s_usb_status, sizeof s_usb_status, "USERDB.BIN check failed (rc=%d)", r);
                s_dirty = 1;
            } else {
                ask_confirm(CONFIRM_DB_RESTORE, 0, "Restore Channel DB",
                            "Replace channel list from USERDB.BIN?", "Current unsaved edits are lost.");
            }
        }
        break;
    }

    case UI_SCR_USB_UPGRADE:
        if (row == 2) { ota_validate_now(); s_dirty = 1; }
        else if (row == 3) {
            if (s_ota_valid != 0) {
                menu_notify("USB Upgrade", "Image not valid - cannot upgrade.", ota_err_text(s_ota_valid));
            } else {
                ask_confirm(CONFIRM_OTA_START, 0, "Confirm Firmware Upgrade",
                            "Write FIRMWARE.BIN to flash now?",
                            "DO NOT POWER OFF. Bootloader is never touched.");
            }
        }
        break;

    case UI_SCR_CH_LIST:
        if (s_chlist_count > 0 && row < s_chlist_count) {
            int idx = s_chlist_map[row];
            pop_screen();
            if (s_ops.tune_channel) s_ops.tune_channel(idx, 1);
            update_led_for_state();
            menu_show_tv_banner(TV_BANNER_MS);
        }
        break;

    default:
        break;
    }
}

/* --- Custom screen renderers ---------------------------------------------- */

static void draw_main_menu(void)
{
    static const char *const k_titles[4] = {
        "Installation", "Setup Channel", "Network Tools", "USB"
    };
    static const char *const k_subs[4] = {
        "Satellite Search  /  TP List  /  DiSEqC & LNB config",
        "Edit Channels  /  Favorites  /  Sort & FTA filter",
        "IP Config  /  Ping  /  WiFi  /  Web & SAT>IP info",
        "Backup firmware & database  /  Upgrade from USB .bin",
    };
    const osdg_theme_t *t = osdg_theme();
    menu_frame_t *f = cur();
    f->sel = clampi(f->sel, 0, 3);

    osd_clear(COLOR_TRANSPARENT);
    osdg_window(WIN_X, WIN_Y, WIN_W, WIN_H, "Main Menu", "AMS NETWORKS");

    for (int i = 0; i < 4; i++) {
        int x = WIN_X + 24, y = 128 + i * 78, w = WIN_W - 48, h = 66;
        int sel = (i == f->sel);
        if (sel) {
            osdg_round_gradient_v(x, y, w, h, 8, t->select_top, t->select_bot);
            osdg_round_border(x, y, w, h, 8, t->accent);
        } else {
            osdg_round_fill(x, y, w, h, 8, t->panel_alt);
            osdg_round_border(x, y, w, h, 8, t->border);
        }

        /* Numbered icon badge. */
        int bx = x + 14, by = y + 11;
        osdg_round_fill(bx, by, 44, 44, 8, sel ? t->title_bot : t->track);
        osdg_round_border(bx, by, 44, 44, 8, sel ? t->accent : t->border);
        char num[2] = { (char)('1' + i), '\0' };
        osdg_text_center(bx + 22, by + 14, 2, 1, num, sel ? t->accent : t->text_dim, 0, 0);

        /* Wide 2x1 title (16x16 px) avoids vertical interline flicker on 576i. */
        osdg_text(x + 76, y + 10, k_titles[i], t->text, 0, 0);
        osdg_text_clipped(x + 76, y + 36, w - 110, k_subs[i],
                          sel ? t->text : t->text_dim, 0, 0);

        /* Chevron. */
        int cx = x + w - 24, cy = y + h / 2;
        osdg_line(cx - 4, cy - 8, cx + 3, cy, sel ? t->text : t->text_dim);
        osdg_line(cx + 3, cy, cx - 4, cy + 8, sel ? t->text : t->text_dim);
    }

    static const osdg_keyhint_t hints[] = {
        { "UP/DN", "Move", 0 }, { "OK", "Open", COLOR_GREEN }, { "EXIT", "Close Menu", COLOR_RED },
    };
    draw_keybar_default(hints, 3);
}

static void draw_scan_progress(void)
{
    const osdg_theme_t *t = osdg_theme();
    char tag[24];
    sat_label(s_scan.sat_idx, tag, sizeof tag);
    osd_clear(COLOR_TRANSPARENT);
    osdg_rect_t body = osdg_window(WIN_X, WIN_Y + 24, WIN_W, WIN_H - 48,
                                   s_scan.blind ? "Satellite Search - Blind Scan"
                                                : "Satellite Search - TP Scan", tag);

    int x = body.x + 10, w = body.w - 20, y = body.y + 8;
    char line[96];
    if (!s_scan_done) {
        snprintf(line, sizeof line, "Scanning %u.%03u MHz  %c  SR %u ksps  22kHz %s",
                 (unsigned)(s_scan.cursor_khz / 1000u), (unsigned)((s_scan.cursor_khz % 1000u)),
                 s_scan.pol ? 'V' : 'H', (unsigned)s_scan.symbol_ksps,
                 (s_scan.blind && s_scan.band_idx == 1) ? "On" : "Off");
    } else {
        char sname[SAT_NAME_LEN + 1];
        sat_label(s_scan.sat_idx, sname, sizeof sname);
        snprintf(line, sizeof line, "Search %s on %s",
                 (s_scan.state == SCAN_ABORTED) ? "aborted (found channels kept)" : "complete",
                 sname);
    }
    osdg_text_clipped(x, y, w, line, t->text, 0, 0);

    osdg_progress_bar(x, y + 32, w, 26, s_scan.progress, t->accent);

    snprintf(line, sizeof line, "Transponders found: %u      Channels found: %u",
             (unsigned)s_scan.found_tps, (unsigned)s_scan.found_channels);
    osdg_text(x, y + 78, line, t->text, 0, 0);
    snprintf(line, sizeof line, "Skipped scrambled:   %u      Mode: %s",
             (unsigned)s_scan.skipped_scrambled, s_scan.fta_only ? "FTA only" : "All");
    osdg_text(x, y + 102, line, t->text_dim, 0, 0);

    tuner_status_t ts;
    tuner_status(&ts);
    int snr_pct = ts.snr_db_x10 * 100 / 200;     /* 20 dB full scale */
    osdg_meter(x, y + 142, w - 10, 110, "Signal AGC", ts.agc_pct, ts.locked);
    osdg_meter(x, y + 168, w - 10, 110, "Quality SNR", ts.locked ? snr_pct : 0, ts.locked);

    osd_hline(x, y + 204, w, t->border);
    if (!s_scan_done) {
        osdg_text(x, y + 216, "Searching... one transponder per step; remote stays active.",
                  t->text_dim, 0, 0);
        static const osdg_keyhint_t hints[] = { { "EXIT", "Stop & Keep Results", COLOR_RED } };
        osdg_keybar(WIN_X + 2, WIN_Y + 24 + WIN_H - 48 - 38, WIN_W - 4, 36, hints, 1);
    } else {
        snprintf(line, sizeof line, "Database total: %u channels saved.",
                 (unsigned)g_db.num_channels);
        osdg_text(x, y + 216, line, t->ok, 0, 0);
        static const osdg_keyhint_t hints[] = {
            { "OK", "Watch TV", COLOR_GREEN }, { "EXIT", "Back", COLOR_RED },
        };
        osdg_keybar(WIN_X + 2, WIN_Y + 24 + WIN_H - 48 - 38, WIN_W - 4, 36, hints, 2);
    }
}

static void fmt_ip(uint32_t ip, char *out, size_t cap)
{
    if (!ip) { copy_str(out, cap, "0.0.0.0 (unassigned)"); return; }
    snprintf(out, cap, "%u.%u.%u.%u", (unsigned)((ip >> 24) & 0xFFu),
             (unsigned)((ip >> 16) & 0xFFu), (unsigned)((ip >> 8) & 0xFFu),
             (unsigned)(ip & 0xFFu));
}

static void fmt_octets(const uint8_t o[4], char *out, size_t cap)
{
    snprintf(out, cap, "%u.%u.%u.%u", (unsigned)o[0], (unsigned)o[1],
             (unsigned)o[2], (unsigned)o[3]);
}

static void draw_net_ip(void)
{
    const osdg_theme_t *t = osdg_theme();
    osd_clear(COLOR_TRANSPARENT);
    osdg_rect_t body = osdg_window(WIN_X, WIN_Y, WIN_W, WIN_H, "IP Configuration",
                                   net_lwip_ready() ? "lwIP" : "No stack");
    int x = body.x + 12, y = body.y + 12;
    char buf[64];

    osdg_text(x, y, "TCP/IP Stack:", t->text_dim, 0, 0);
    osdg_text(x + 200, y, net_lwip_ready() ? "Bound" : "Not bound (no driver)", t->text, 0, 0);
    osdg_text(x, y + 28, "Link State:", t->text_dim, 0, 0);
    osdg_text(x + 200, y + 28, net_state_name(), net_link_up() ? t->ok : t->warn, 0, 0);
    osdg_text(x, y + 56, "Active IPv4:", t->text_dim, 0, 0);
    fmt_ip(net_local_ip(), buf, sizeof buf);
    osdg_text(x + 200, y + 56, buf, t->text, 0, 0);

    osd_hline(x, y + 86, body.w - 24, t->border);
    osdg_text(x, y + 98, "Configuration Profile", t->accent, 0, 0);
    osdg_text(x, y + 124, "Address Mode:", t->text_dim, 0, 0);
    osdg_text(x + 200, y + 124, s_use_dhcp ? "DHCP (automatic)" : "Static (profile)", t->text, 0, 0);
    fmt_octets(s_static_ip, buf, sizeof buf);
    osdg_text(x, y + 150, "Static IP:", t->text_dim, 0, 0);
    osdg_text(x + 200, y + 150, buf, t->text, 0, 0);
    fmt_octets(s_static_mask, buf, sizeof buf);
    osdg_text(x, y + 174, "Subnet Mask:", t->text_dim, 0, 0);
    osdg_text(x + 200, y + 174, buf, t->text, 0, 0);
    fmt_octets(s_static_gw, buf, sizeof buf);
    osdg_text(x, y + 198, "Gateway:", t->text_dim, 0, 0);
    osdg_text(x + 200, y + 198, buf, t->text, 0, 0);

    draw_note(net_lwip_ready()
              ? "Static profile shown for bring-up; active address is assigned by lwIP."
              : "Bind a net_lwip_ops_t driver (Ethernet / RT5370) to enable IP.",
              t->text_dim);
    draw_keybar_default(k_hints_back, 2);
}

static void draw_net_web(void)
{
    const osdg_theme_t *t = osdg_theme();
    osd_clear(COLOR_TRANSPARENT);
    osdg_rect_t body = osdg_window(WIN_X, WIN_Y, WIN_W, WIN_H, "Web Control & SAT>IP Info",
                                   g_sat2ip.running ? "RUNNING" : "STOPPED");
    int x = body.x + 12, y = body.y + 4;
    char ip[40], line[96];
    fmt_ip(net_local_ip(), ip, sizeof ip);

    snprintf(line, sizeof line, "Receiver IP      : %s", ip);
    osdg_text(x, y, line, t->text, 0, 0);
    snprintf(line, sizeof line, "SAT>IP Server    : %s (SSDP :1900, RTSP :554)",
             g_sat2ip.running ? "Running" : "Stopped");
    osdg_text(x, y + 24, line, g_sat2ip.running ? t->ok : t->warn, 0, 0);
    snprintf(line, sizeof line, "Active Clients   : %d", sat2ip_client_count());
    osdg_text(x, y + 48, line, t->text, 0, 0);
    snprintf(line, sizeof line, "RTSP Requests    : %u   TS errors: %u",
             (unsigned)g_sat2ip.rtsp_requests, (unsigned)g_sat2ip.ts_errors);
    osdg_text(x, y + 72, line, t->text_dim, 0, 0);

    osdg_text(x, y + 102, "VLC / SAT>IP client URL example:", t->accent, 0, 0);
    uint32_t v = net_local_ip();
    if (v) {
        snprintf(line, sizeof line, "rtsp://%u.%u.%u.%u:554/?src=1&freq=3727&pol=h&sr=27500",
                 (unsigned)((v >> 24) & 0xFFu), (unsigned)((v >> 16) & 0xFFu),
                 (unsigned)((v >> 8) & 0xFFu), (unsigned)(v & 0xFFu));
    } else {
        copy_str(line, sizeof line, "rtsp://<receiver-ip>:554/?src=1&freq=...&pol=h&sr=...");
    }
    osdg_text_clipped(x, y + 124, body.w - 20, line, t->text_dim, 0, 0);

    /* Row 0: server start/stop toggle drawn as a normal selectable row. */
    osdg_list_row(body.x + 2, y + 162, body.w - 14, ROW_H, 1, 0,
                  g_sat2ip.running ? "[ Stop SAT>IP Server ]" : "[ Start SAT>IP Server ]", 0, 0);

    snprintf(line, sizeof line, "FW %s (%s)  |  Chip 0x%04X rev %u",
             FW_VERSION_STR, FW_BUILD_DATE, hal_soc_chip_id(), hal_soc_rev_id());
    draw_note(line, t->text_dim);
    static const osdg_keyhint_t hints[] = {
        { "OK", "Start / Stop", COLOR_GREEN }, { "EXIT", "Back", COLOR_RED },
    };
    draw_keybar_default(hints, 2);
}

static void draw_ota_progress(void)
{
    const osdg_theme_t *t = osdg_theme();
    osd_clear(COLOR_TRANSPARENT);
    osdg_rect_t body = osdg_window(WIN_X, WIN_Y + 40, WIN_W, WIN_H - 80,
                                   "USB Firmware Upgrade", ota_part_name(s_ota_part));
    int x = body.x + 14, w = body.w - 28, y = body.y + 16;

    if (s_ota_running) {
        osdg_text(x, y, "Writing FIRMWARE.BIN - DO NOT POWER OFF", t->warn, 0, 0);
        osdg_progress_bar(x, y + 36, w, 28, s_ota_pct, t->warn);
        char line[80];
        snprintf(line, sizeof line, "Stage: %s   Target: %s (bootloader protected)",
                 s_ota_stage, ota_part_name(s_ota_part));
        osdg_text(x, y + 84, line, t->text, 0, 0);
        osdg_text(x, y + 116, "Front panel shows UPG until flash verify completes.",
                  t->text_dim, 0, 0);
    } else if (s_ota_done && s_ota_rc == 0) {
        osdg_text(x, y, "Upgrade complete and verified!", t->ok, 0, 0);
        osdg_progress_bar(x, y + 36, w, 28, 100, t->ok);
        osdg_text(x, y + 84, "Press OK to reboot into the new firmware.", t->text, 0, 0);
        static const osdg_keyhint_t hints[] = { { "OK", "Reboot Now", COLOR_GREEN } };
        osdg_keybar(WIN_X + 2, WIN_Y + 40 + WIN_H - 80 - 38, WIN_W - 4, 36, hints, 1);
    } else {
        char line[80];
        snprintf(line, sizeof line, "Upgrade failed (rc=%d).", s_ota_rc);
        osdg_text(x, y, line, t->err, 0, 0);
        osdg_progress_bar(x, y + 36, w, 28, s_ota_pct, t->err);
        osdg_text(x, y + 84, "Bootloader was not modified. Do not reboot if", t->text, 0, 0);
        osdg_text(x, y + 104, "maincode verify failed; retry with a valid image.", t->text, 0, 0);
        static const osdg_keyhint_t hints[] = { { "EXIT", "Back", COLOR_RED } };
        osdg_keybar(WIN_X + 2, WIN_Y + 40 + WIN_H - 80 - 38, WIN_W - 4, 36, hints, 1);
    }
}

static void draw_sysinfo(void)
{
    const osdg_theme_t *t = osdg_theme();
    avdec_status_t av;
    avdec_status(&av);
    tuner_status_t ts;
    tuner_status(&ts);
    char ip[40];
    fmt_ip(net_local_ip(), ip, sizeof ip);

    osd_clear(COLOR_TRANSPARENT);
    osdg_rect_t body = osdg_window(WIN_X, WIN_Y, WIN_W, WIN_H, "System Information", "AMS NETWORKS");
    int x = body.x + 8, y = body.y + 4;
    char line[96];
    static const char *const k_keys[9] = {
        "Firmware", "Chip / CPU", "Straps", "Database",
        "Tuner", "Decoder", "Network", "SAT>IP", "Uptime / IR"
    };
    for (int i = 0; i < 9; i++) osdg_text(x, y + i * 30, k_keys[i], t->accent, 0, 0);
    int vx = x + 112;

    snprintf(line, sizeof line, "%s (%s)  freestanding C99", FW_VERSION_STR, FW_BUILD_DATE);
    osdg_text(vx, y + 0 * 30, line, t->text, 0, 0);
    snprintf(line, sizeof line, "ID 0x%04X rev %u  @ %u MHz (24KEc)",
             hal_soc_chip_id(), hal_soc_rev_id(), (unsigned)BOARD_CPU_MHZ);
    osdg_text(vx, y + 1 * 30, line, t->text, 0, 0);
    snprintf(line, sizeof line, "0x%08X", (unsigned)hal_soc_straps());
    osdg_text(vx, y + 2 * 30, line, t->text, 0, 0);
    snprintf(line, sizeof line, "seq %u  %u sats  %u TPs  %u channels",
             (unsigned)g_db.seq, (unsigned)g_db.num_sats, (unsigned)g_db.num_tps,
             (unsigned)g_db.num_channels);
    osdg_text(vx, y + 3 * 30, line, t->text, 0, 0);
    snprintf(line, sizeof line, "%s  SNR %d.%d dB  BER 1e-%u",
             ts.locked ? "LOCKED" : "NO LOCK", ts.snr_db_x10 / 10, ts.snr_db_x10 % 10, ts.ber_log);
    osdg_text(vx, y + 4 * 30, line, ts.locked ? t->ok : t->warn, 0, 0);
    snprintf(line, sizeof line, "VPID 0x%04X  APID 0x%04X  %s",
             av.video_pid, av.audio_pid, av.frozen ? "FROZEN" : "ok");
    osdg_text(vx, y + 5 * 30, line, t->text, 0, 0);
    snprintf(line, sizeof line, "%s  %s", net_state_name(), ip);
    osdg_text_clipped(vx, y + 6 * 30, body.w - 120, line, t->text, 0, 0);
    snprintf(line, sizeof line, "%d client(s)  %u TS errors",
             sat2ip_client_count(), (unsigned)g_sat2ip.ts_errors);
    osdg_text(vx, y + 7 * 30, line, t->text, 0, 0);
    snprintf(line, sizeof line, "%u s  tasks %u  IR ok %u bad %u",
             (unsigned)(s_now / 1000u), (unsigned)osal_task_count(),
             (unsigned)ir_frames_ok(), (unsigned)ir_frames_bad());
    osdg_text(vx, y + 8 * 30, line, t->text, 0, 0);

    draw_keybar_default(k_hints_back, 2);
}

static void draw_confirm(void)
{
    const osdg_theme_t *t = osdg_theme();
    osd_clear(COLOR_TRANSPARENT);
    osdg_dialog(s_confirm_title, s_confirm_l1, s_confirm_l2, 0, 0, t->warn);
    int y = (OSD_H - 224) / 2 + 164;
    int sel = cur()->sel;       /* 0 = Yes, 1 = No (default) */
    osdg_list_row(OSD_W / 2 - 210, y, 200, 36, sel == 1, 0, "  NO - Cancel", 0, 0);
    osdg_list_row(OSD_W / 2 + 10, y, 200, 36, sel == 0, 0, "  YES - Confirm", 0, 0);
}

static void draw_message(void)
{
    osd_clear(COLOR_TRANSPARENT);
    osdg_dialog(s_msg_title, s_msg_l1, s_msg_l2, 0, "OK / EXIT to close", osdg_theme()->accent);
}

static void draw_keyboard_screen(void)
{
    const osdg_theme_t *t = osdg_theme();
    osd_clear(COLOR_TRANSPARENT);
    osdg_rect_t body = osdg_window(96, 72, 528, 436,
                                   s_kb_purpose == KB_PURPOSE_RENAME ? "Rename Channel" : "WiFi Password",
                                   s_kb_masked ? "WPA" : "TEXT");
    const char *label = s_kb_purpose == KB_PURPOSE_RENAME ? "Channel name:" : s_wifi.chosen_ssid;
    osdg_keyboard(body.x + 4, body.y + 4, label, s_kb_buf, s_kb_masked,
                  s_kb_cell, s_kb_shift, s_kb_max);
    static const osdg_keyhint_t hints[] = {
        { "Arrows", "Move", 0 }, { "OK", "Type / Accept", COLOR_GREEN }, { "EXIT", "Cancel", COLOR_RED },
    };
    osdg_keybar(96 + 2, 72 + 436 - 38, 528 - 4, 36, hints, 3);
    (void)t;
}

/* --- master render --------------------------------------------------------- */

void menu_render_if_dirty(void)
{
    if (!s_dirty) return;
    s_dirty = 0;

    menu_frame_t *f = cur();
    switch (f->id) {
    case UI_SCR_TV:             refresh_tv_view(); break;
    case UI_SCR_MAIN_MENU:      draw_main_menu(); break;
    case UI_SCR_SCAN_PROGRESS:  draw_scan_progress(); break;
    case UI_SCR_NET_IP:         draw_net_ip(); break;
    case UI_SCR_NET_WEB:        draw_net_web(); break;
    case UI_SCR_OTA_PROGRESS:   draw_ota_progress(); break;
    case UI_SCR_SYSINFO:        draw_sysinfo(); break;
    case UI_SCR_KEYBOARD:       draw_keyboard_screen(); break;
    case UI_SCR_PIN:            draw_pin(); break;
    case UI_SCR_CONFIRM:        draw_confirm(); break;
    case UI_SCR_MESSAGE:        draw_message(); break;

    default: {
        list_view_t v;
        memset(&v, 0, sizeof v);
        v.title = menu_screen_name(f->id);
        v.count = screen_row_count(f->id);
        v.tag = "AMS NETWORKS";
        switch (f->id) {
        case UI_SCR_SAT_SEARCH: v.note = "OK edits a value (UP/DN change, OK done). Start Search begins."; v.has_note = 1; break;
        case UI_SCR_TP_LIST:
            v.note = (s_tp_count == 0) ? "No TPs on this satellite. OK on Add Transponder creates one." : 0;
            v.has_note = v.note != 0;
            break;
        case UI_SCR_TP_EDIT:    v.note = s_tp_status[0] ? s_tp_status : "OK edits value; Save & Test Lock tunes the TP."; v.has_note = 1; break;
        case UI_SCR_DISEQC:     v.note = s_diseqc_status[0] ? s_diseqc_status : "OK edits value; Apply saves & sends switch burst."; v.has_note = 1; break;
        case UI_SCR_CH_EDIT:    v.note = "Flags: F=favorite  L=parental lock  $=scrambled"; v.has_note = 1; break;
        case UI_SCR_FAVORITES:  v.note = "OK toggles [x] favorite membership."; v.has_note = 1; break;
        case UI_SCR_NET_PING:
            if (s_ping_status[0]) v.note = s_ping_status;
            else if (s_ping_sent) {
                snprintf(s_ping_status, sizeof s_ping_status, "Sent %d  Recv %d  Last RTT %u ms",
                         s_ping_sent, s_ping_recv, (unsigned)s_ping_rtt_ms);
                v.note = s_ping_status;
            } else v.note = "OK edits target IP octets; Start sends 4 UDP echo probes.";
            v.has_note = 1;
            break;
        case UI_SCR_NET_WIFI:   v.note = s_wifi_status[0] ? s_wifi_status : "OK on an AP opens password entry."; v.has_note = 1; break;
        case UI_SCR_USB_BACKUP:
            v.note = s_usb_status[0] ? s_usb_status
                   : (usb_backup_available() ? "USB ready. Firmware backup covers maincode only." : "No USB storage detected.");
            v.has_note = 1;
            break;
        case UI_SCR_USB_UPGRADE:
            v.note = ota_err_text(s_ota_valid);
            v.note_color = (s_ota_valid == 0) ? osdg_theme()->ok : osdg_theme()->warn;
            v.has_note = 1;
            break;
        case UI_SCR_CH_LIST:    v.note = "OK tunes the highlighted channel. EXIT keeps current."; v.has_note = 1; break;
        default: break;
        }
        draw_list_frame(&v, build_row);
        break;
    }
    }

    /* Progress overlay for maincode USB backup runs synchronously in 64 KiB steps. */
    if (f->id == UI_SCR_USB_BACKUP && s_usb_pct >= 0 && s_usb_pct < 100) {
        osdg_progress_bar(WIN_X + 24, WIN_Y + WIN_H - 100, WIN_W - 48, 22, s_usb_pct,
                          osdg_theme()->accent);
    }
    /* Volume pill floats above menus as well as TV while its hold timer runs. */
    if (f->id != UI_SCR_TV && (int32_t)(s_now - s_vol_until) < 0)
        osdg_volume_osd(s_vol_pct, s_vol_muted);
    osd_commit();
}

/* --- lifecycle & navigation entry points ---------------------------------- */

void menu_engine_init(const menu_host_ops_t *ops)
{
    if (ops) s_ops = *ops;
    memset(s_stack, 0, sizeof s_stack);
    s_depth = 1;
    s_stack[0].id = UI_SCR_TV;
    s_now = hal_millis();
    s_tv_banner_until = 0;
    s_vol_until = 0;
    s_wifi_connecting = 0;
    s_ota_running = 0;
    s_ota_done = 0;
    s_confirm_act = CONFIRM_NONE;
    s_cfg_sat = (g_db.active_sat < g_db.num_sats) ? g_db.active_sat : 0;
    osdg_set_theme(0);
    s_dirty = 1;
}

void menu_enter_tv(void)
{
    s_depth = 1;
    s_stack[0].id = UI_SCR_TV;
    s_stack[0].edit = 0;
    s_now = hal_millis();
    int ch = s_ops.current_channel ? s_ops.current_channel() : -1;
    s_tv_banner_until = (ch >= 0) ? (s_now + 2500u) : 0u;
    s_vol_until = 0;
    update_led_for_state();
    s_dirty = 1;
    menu_render_if_dirty();
}

void menu_open_main(void)
{
    if (cur()->id == UI_SCR_TV) {
        ir_flush();
        push_screen(UI_SCR_MAIN_MENU);
        menu_render_if_dirty();
    }
}

void menu_toggle_main(void)
{
    if (cur()->id == UI_SCR_TV) menu_open_main();
    else if (cur()->id == UI_SCR_MAIN_MENU) menu_close_all();
    else {
        /* MENU from a sub-screen jumps straight back to the Main Menu root. */
        if (s_ota_running) return;
        if (menu_scan_active()) { scan_abort(&s_scan); s_scan_done = 1; after_db_edit(); }
        ping_stop();
        while (s_depth > 1 && cur()->id != UI_SCR_MAIN_MENU) s_depth--;
        if (cur()->id != UI_SCR_MAIN_MENU) push_screen(UI_SCR_MAIN_MENU);
        cur()->edit = 0;
        update_led_for_state();
        s_dirty = 1;
        menu_render_if_dirty();
    }
}

void menu_close_all(void)
{
    if (s_ota_running) return;      /* never abandon an in-flight flash write UI */
    if (menu_scan_active()) { scan_abort(&s_scan); after_db_edit(); }
    ping_stop();
    s_depth = 1;
    s_stack[0].id = UI_SCR_TV;
    s_stack[0].edit = 0;
    update_led_for_state();
    s_dirty = 1;
    menu_render_if_dirty();
}

void menu_back(void)
{
    menu_frame_t *f = cur();
    if (s_ota_running) return;      /* locked while flash is being written */

    if (f->id == UI_SCR_TV) {
        /* EXIT on TV dismisses an on-screen banner if one is up. */
        if ((int32_t)(s_now - s_tv_banner_until) < 0 || (int32_t)(s_now - s_vol_until) < 0) {
            s_tv_banner_until = 0; s_vol_until = 0; s_dirty = 1; menu_render_if_dirty();
        }
        return;
    }
    if (f->edit) {
        write_edit_value(f->id, f->sel, f->saved);
        f->edit = 0;
        s_dirty = 1;
        return;
    }
    if (f->id == UI_SCR_CONFIRM) { s_confirm_act = CONFIRM_NONE; pop_screen(); return; }
    if (f->id == UI_SCR_SCAN_PROGRESS) {
        if (!s_scan_done) { scan_abort(&s_scan); s_scan_done = 1; after_db_edit(); }
        pop_screen();
        return;
    }
    if (f->id == UI_SCR_NET_PING) ping_stop();
    pop_screen();
}

void menu_open_channel_list(void)
{
    if (g_db.num_channels == 0) {
        menu_notify("Channel List", "No channels in the database.", "Press MENU -> Installation to scan.");
        return;
    }
    rebuild_chlist_map();
    if (cur()->id != UI_SCR_TV) menu_close_all();
    push_screen(UI_SCR_CH_LIST);
    int ch = s_ops.current_channel ? s_ops.current_channel() : -1;
    for (int i = 0; i < s_chlist_count; i++)
        if (s_chlist_map[i] == (uint16_t)ch) { cur()->sel = i; break; }
    s_dirty = 1;
}

void menu_open_system_info(void)
{
    if (s_ota_running) return;
    if (cur()->id == UI_SCR_SYSINFO) { menu_back(); return; }
    push_screen(UI_SCR_SYSINFO);
}

void menu_show_tv_banner(uint32_t hold_ms)
{
    s_tv_banner_until = s_now + (hold_ms ? hold_ms : TV_BANNER_MS);
    s_vol_until = 0;
    update_led_for_state();
    s_dirty = 1;
}

void menu_show_volume(unsigned vol, int muted)
{
    s_now = hal_millis();
    s_vol_pct = vol;
    s_vol_muted = muted;
    s_vol_until = s_now + VOL_OSD_MS;
    s_dirty = 1;
    menu_render_if_dirty();
}

/* --- key dispatch ---------------------------------------------------------- */

void menu_handle_key(uint16_t key)
{
    if (key == KEY_NONE) return;
    s_now = hal_millis();
    menu_frame_t *f = cur();

    if (s_ota_running) return;      /* ignore all keys during flash erase/program */

    if (key == KEY_MENU) { menu_toggle_main(); return; }

    if (f->id == UI_SCR_TV) {
        switch (key) {
        case KEY_OK: case KEY_LIST: menu_open_channel_list(); break;
        case KEY_INFO: menu_show_tv_banner(TV_BANNER_MS); break;
        case KEY_EXIT: menu_back(); break;
        case KEY_SAT:  start_search_now(); break;
        default: break;
        }
        return;
    }

    if (f->id == UI_SCR_KEYBOARD) { keyboard_key(key); return; }
    if (f->id == UI_SCR_PIN)      { pin_key(key); return; }

    if (f->id == UI_SCR_CONFIRM) {
        switch (key) {
        case KEY_LEFT: case KEY_RIGHT: case KEY_UP: case KEY_DOWN:
            f->sel = !f->sel; s_dirty = 1; break;
        case KEY_OK:
            if (f->sel == 0) exec_confirm();
            else { s_confirm_act = CONFIRM_NONE; pop_screen(); }
            break;
        case KEY_EXIT: menu_back(); break;
        default: break;
        }
        return;
    }

    if (f->id == UI_SCR_MESSAGE) {
        if (key == KEY_OK || key == KEY_EXIT) pop_screen();
        return;
    }

    if (f->id == UI_SCR_OTA_PROGRESS) {
        if (s_ota_done) {
            if (s_ota_rc == 0 && key == KEY_OK && s_ops.request_reboot) s_ops.request_reboot();
            else if (key == KEY_EXIT || (s_ota_rc != 0 && key == KEY_OK)) pop_screen();
        }
        return;
    }

    if (f->id == UI_SCR_SCAN_PROGRESS) {
        if (key == KEY_EXIT) menu_back();
        else if (key == KEY_OK && s_scan_done) {
            if (g_db.num_channels > 0 && s_ops.tune_channel) {
                int target = (g_db.last_channel < g_db.num_channels) ? g_db.last_channel : 0;
                s_ops.tune_channel(target, 1);
            }
            menu_close_all();
            menu_show_tv_banner(TV_BANNER_MS);
        }
        return;
    }

    if (f->id == UI_SCR_SYSINFO || f->id == UI_SCR_NET_IP) {
        if (key == KEY_EXIT || key == KEY_OK || key == KEY_INFO) menu_back();
        return;
    }

    if (f->id == UI_SCR_MAIN_MENU) {
        switch (key) {
        case KEY_UP:   f->sel = wrapi(f->sel - 1, 4); s_dirty = 1; break;
        case KEY_DOWN: f->sel = wrapi(f->sel + 1, 4); s_dirty = 1; break;
        case KEY_EXIT: menu_back(); break;
        case KEY_OK:
            if (f->sel == 0) push_screen(UI_SCR_INSTALL);
            else if (f->sel == 1) push_screen(UI_SCR_SETUP_CH);
            else if (f->sel == 2) push_screen(UI_SCR_NETWORK);
            else if (f->sel == 3) push_screen(UI_SCR_USB);
            break;
        case KEY_1: f->sel = 0; push_screen(UI_SCR_INSTALL); break;
        case KEY_2: f->sel = 1; push_screen(UI_SCR_SETUP_CH); break;
        case KEY_3: f->sel = 2; push_screen(UI_SCR_NETWORK); break;
        case KEY_4: f->sel = 3; push_screen(UI_SCR_USB); break;
        default: break;
        }
        return;
    }

    /* Generic list-based screens. */
    int count = screen_row_count(f->id);
    if (count <= 0) { if (key == KEY_EXIT || key == KEY_OK) menu_back(); return; }

    switch (key) {
    case KEY_EXIT:
        menu_back();
        return;
    case KEY_UP:
        if (f->edit) adjust_value(-1, 0);
        else { f->sel = wrapi(f->sel - 1, count); }
        s_dirty = 1;
        return;
    case KEY_DOWN:
        if (f->edit) adjust_value(+1, 0);
        else { f->sel = wrapi(f->sel + 1, count); }
        s_dirty = 1;
        return;
    case KEY_LEFT:
        if (row_editable(f->id, f->sel)) adjust_value(-1, !f->edit);
        else { f->sel = clampi(f->sel - 8, 0, count - 1); }
        s_dirty = 1;
        return;
    case KEY_RIGHT:
        if (row_editable(f->id, f->sel)) adjust_value(+1, !f->edit);
        else { f->sel = clampi(f->sel + 8, 0, count - 1); }
        s_dirty = 1;
        return;
    case KEY_OK:
        activate_row();
        s_dirty = 1;
        return;
    case KEY_INFO:
        push_screen(UI_SCR_SYSINFO);
        return;
    default:
        /* Numeric shortcut 1..9 on small flat submenus. */
        if (key >= KEY_1 && key <= KEY_9 && !f->edit) {
            int idx = (int)(key - KEY_1);
            if (idx < count) { f->sel = idx; activate_row(); s_dirty = 1; }
        }
        return;
    }
}

/* --- periodic non-blocking pump ------------------------------------------- */

static void scan_finished_now(void)
{
    s_scan_done = 1;
    scan_report(&s_scan);
    after_db_edit();
    if (g_db.num_channels > 0 && s_ops.tune_channel && s_scan.state == SCAN_DONE) {
        int target = (g_db.last_channel < g_db.num_channels) ? g_db.last_channel : 0;
        s_ops.tune_channel(target, 0);
    }
    update_led_for_state();
    ir_flush();
    s_dirty = 1;
}

void menu_tick(uint32_t now_ms)
{
    s_now = now_ms;

    if (menu_scan_active() && (int32_t)(s_now - s_next_scan_step) >= 0) {
        int r = scan_step(&s_scan);
        s_next_scan_step = s_now + SCAN_STEP_MS;
        if (r != 0) scan_finished_now();
        else s_dirty = 1;
    }

    if (cur()->id == UI_SCR_NET_PING) ping_tick();
    if (cur()->id == UI_SCR_NET_WIFI || s_wifi_connecting) wifi_tick();

    if (cur()->id == UI_SCR_MESSAGE && s_msg_until && (int32_t)(s_now - s_msg_until) >= 0) {
        s_msg_until = 0;
        pop_screen();
    }

    /* Overlays must also redraw ONCE on the tick after their hold expires, so
     * a banner or volume pill never stays frozen on screen until the next key. */
    static int s_had_overlay;
    int overlay_now = ((int32_t)(s_now - s_tv_banner_until) < 0) ||
                      ((int32_t)(s_now - s_vol_until) < 0);
    if (cur()->id == UI_SCR_TV) {
        if (overlay_now || s_had_overlay) s_dirty = 1;
    } else if ((cur()->id == UI_SCR_SYSINFO || cur()->id == UI_SCR_NET_IP ||
                cur()->id == UI_SCR_NET_WEB || menu_scan_active()) &&
               (uint32_t)(s_now - s_last_live_draw) >= LIVE_REFRESH_MS) {
        s_dirty = 1;
    }
    if (s_had_overlay && !overlay_now) s_dirty = 1;
    s_had_overlay = overlay_now;

    if (s_dirty) {
        s_last_live_draw = s_now;
        menu_render_if_dirty();
    }
}
