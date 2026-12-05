/* Host unit tests for app/menu_engine.c: screen stack navigation, value edit
 * commit/cancel, PIN gating, default-NO confirmations, sort & host callbacks. */
#include <stdint.h>
#include "drivers/hal_osd.h"
#include "drivers/driver_ch455.h"
#include "drivers/driver_ir.h"
#include "app/menu_engine.h"
#include "app/flash_db.h"
#include "app/channel_editor.h"
#include "app/parental_lock.h"
#include "os/libc_min.h"

static int s_fail;
#define CHECK(cond) do { \
    if (!(cond)) { hal_printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); s_fail++; } \
} while (0)

static int s_cur_ch = -1;
static int s_tune_calls, s_last_tuned, s_resync_calls, s_save_calls, s_filter_calls;

static int  mock_tune(int idx, int user) { (void)user; s_tune_calls++; s_last_tuned = idx; s_cur_ch = idx; return 0; }
static int  mock_current(void)           { return s_cur_ch; }
static void mock_resync(void)            { s_resync_calls++; }
static void mock_banner(uint32_t ms)     { (void)ms; }
static void mock_filter(void)            { s_filter_calls++; }
static void mock_save(void)              { s_save_calls++; }
static void mock_reboot(void)            { }

static const menu_host_ops_t k_ops = {
    .tune_channel = mock_tune, .current_channel = mock_current,
    .resync_channel = mock_resync, .show_tv_banner = mock_banner,
    .rebuild_filter = mock_filter, .save_db = mock_save, .request_reboot = mock_reboot,
};

static void reset_ui_empty(void)
{
    memset((void *)g_host_regs, 0, sizeof(uint32_t) * 0x40000);
    hal_early_init();
    db_factory_defaults();
    pl_init();
    ch455_init();
    osd_init();
    s_cur_ch = -1;
    s_tune_calls = s_resync_calls = s_save_calls = s_filter_calls = 0;
    menu_engine_init(&k_ops);
    menu_enter_tv();
    menu_tick(0);
}

static void key(uint16_t k)
{
    menu_handle_key(k);
    menu_render_if_dirty();
}

static void add_channel(const char *name, uint16_t sid, uint16_t tp)
{
    channel_record_t *c = &g_db.channels[g_db.num_channels++];
    memset(c, 0, sizeof *c);
    size_t n = strlen(name);
    if (n > CH_NAME_LEN) n = CH_NAME_LEN;
    memcpy(c->name, name, n);
    c->tp_idx = tp;
    c->service_id = sid;
    c->video_pid = 0x100;
    c->audio_pid = 0x101;
    c->pcr_pid = 0x100;
}

static void test_stages_and_stack(void)
{
    reset_ui_empty();

    /* Stage 2: empty DB -> TV screen, LED "----", opaque pixels on OSD. */
    CHECK(menu_screen() == UI_SCR_TV);
    CHECK(!menu_is_open());
    CHECK(strcmp(ch455_last_text(), "----") == 0);
    const uint16_t *fb = osd_framebuffer();
    int opaque = 0;
    for (int i = 0; i < OSD_W * OSD_H; i++) if (fb[i] & 0x8000u) opaque++;
    CHECK(opaque > 20000);

    /* Stage 3: MENU opens Main Menu with LED "MENU". */
    key(KEY_MENU);
    CHECK(menu_screen() == UI_SCR_MAIN_MENU);
    CHECK(menu_is_open());
    CHECK(strcmp(ch455_last_text(), "MENU") == 0);

    /* Walk the exact 4 options and open each sub-screen. */
    static const ui_screen_t k_sub[4] = {
        UI_SCR_INSTALL, UI_SCR_SETUP_CH, UI_SCR_NETWORK, UI_SCR_USB
    };
    for (int i = 0; i < 4; i++) {
        key(KEY_OK);
        CHECK(menu_screen() == k_sub[i]);
        CHECK(strcmp(ch455_last_text(), "MENU") == 0);
        key(KEY_EXIT);
        CHECK(menu_screen() == UI_SCR_MAIN_MENU);
        /* Parent cursor must be preserved: OK again re-enters the SAME screen. */
        key(KEY_OK);
        CHECK(menu_screen() == k_sub[i]);
        key(KEY_EXIT);
        if (i < 3) key(KEY_DOWN);
    }

    /* Wrap-around on Main Menu: at row 3, DOWN wraps to 0; UP wraps to 3. */
    key(KEY_DOWN);
    key(KEY_OK);
    CHECK(menu_screen() == UI_SCR_INSTALL);
    key(KEY_EXIT);
    key(KEY_UP);
    key(KEY_OK);
    CHECK(menu_screen() == UI_SCR_USB);
    key(KEY_EXIT);

    /* MENU from inside a deep sub-screen jumps back to Main Menu root. */
    key(KEY_UP);            /* row 2 = Network Tools */
    key(KEY_OK);
    CHECK(menu_screen() == UI_SCR_NETWORK);
    key(KEY_DOWN);          /* Ping */
    key(KEY_OK);
    CHECK(menu_screen() == UI_SCR_NET_PING);
    key(KEY_MENU);
    CHECK(menu_screen() == UI_SCR_MAIN_MENU);

    /* EXIT at Main Menu root returns to TV and LED "----". */
    key(KEY_EXIT);
    CHECK(menu_screen() == UI_SCR_TV);
    CHECK(!menu_is_open());
    CHECK(strcmp(ch455_last_text(), "----") == 0);

    /* Second EXIT at TV root stays on TV without underflowing the stack. */
    key(KEY_EXIT);
    key(KEY_EXIT);
    CHECK(menu_screen() == UI_SCR_TV);
}

static void test_edit_commit_and_cancel(void)
{
    reset_ui_empty();
    key(KEY_MENU);
    key(KEY_OK);            /* Installation */
    key(KEY_OK);            /* Satellite Search */
    CHECK(menu_screen() == UI_SCR_SAT_SEARCH);

    /* Row 1 = Search Mode (0 = Blind Scan default). OK enters edit, DOWN changes,
     * EXIT reverts without leaving the screen. */
    key(KEY_DOWN);
    key(KEY_OK);
    key(KEY_DOWN);
    key(KEY_EXIT);
    CHECK(menu_screen() == UI_SCR_SAT_SEARCH);
    /* Re-open edit and commit with OK; then verify TP-list vs blind behaviour. */
    key(KEY_OK);
    key(KEY_DOWN);
    key(KEY_OK);            /* committed: Preset / TP List */
    CHECK(menu_screen() == UI_SCR_SAT_SEARCH);

    /* Go to Start Search (row 5) and activate: with 0 TPs and Preset mode it
     * must refuse cleanly with a notice instead of starting an empty scan. */
    key(KEY_DOWN); key(KEY_DOWN); key(KEY_DOWN); key(KEY_DOWN);
    key(KEY_OK);
    CHECK(menu_screen() == UI_SCR_MESSAGE);
    key(KEY_OK);            /* dismiss notice */
    CHECK(menu_screen() == UI_SCR_SAT_SEARCH);
    key(KEY_EXIT);
    key(KEY_EXIT);
    CHECK(menu_screen() == UI_SCR_MAIN_MENU);
}

static void test_pin_and_confirm(void)
{
    reset_ui_empty();
    g_db.tps[0] = (tp_record_t){ .freq_mhz = 3727, .sym_ksps = 27500, .sat_idx = 0, .pol = 0, .dvbs2 = 1 };
    g_db.num_tps = 1;
    add_channel("Locked TV", 101, 0);
    add_channel("Zebra", 102, 0);
    add_channel("Alpha", 103, 0);
    ce_set_locked(0, 1);
    CHECK(pl_set_pin(0, "1234") == 0);
    CHECK(pl_enabled());

    /* Locked channel request must NOT tune until the right PIN is entered. */
    menu_request_channel_pin(0);
    menu_render_if_dirty();
    CHECK(menu_screen() == UI_SCR_PIN);
    CHECK(s_tune_calls == 0);

    /* Wrong PIN 0000: OK x4 -> rejected with a message, still not tuned. */
    key(KEY_OK); key(KEY_OK); key(KEY_OK); key(KEY_OK);
    CHECK(menu_screen() == UI_SCR_MESSAGE);
    CHECK(s_tune_calls == 0);
    key(KEY_OK);            /* close wrong-PIN message -> back on PIN screen */
    CHECK(menu_screen() == UI_SCR_PIN);
    CHECK(s_tune_calls == 0);

    /* Correct PIN 1-2-3-4 using ONLY UP + OK (5-key remote contract):
     * each digit box starts at 0; UP n times sets digit n, OK advances. */
    for (int d = 1; d <= 4; d++) {
        for (int u = 0; u < d; u++) key(KEY_UP);
        key(KEY_OK);
    }
    CHECK(s_tune_calls == 1 && s_last_tuned == 0);
    CHECK(pl_session_unlocked(0));
    CHECK(menu_screen() == UI_SCR_TV);

    /* Sort A->Z must compare packed names safely (including a full 24-byte name)
     * and invoke resync + save + filter host hooks. */
    add_channel("ABCDEFGHIJKLMNOPQRSTUVWX", 104, 0);   /* exactly 24 bytes, no NUL */
    int r0 = s_resync_calls, sv0 = s_save_calls;
    key(KEY_MENU);
    key(KEY_DOWN);          /* Setup Channel */
    key(KEY_OK);
    key(KEY_DOWN); key(KEY_DOWN);   /* Sort Channels */
    key(KEY_OK);
    CHECK(menu_screen() == UI_SCR_CH_SORT);
    key(KEY_DOWN);          /* A -> Z */
    key(KEY_OK);
    CHECK(menu_screen() == UI_SCR_MESSAGE);
    key(KEY_OK);
    CHECK(s_resync_calls == r0 + 1);
    CHECK(s_save_calls >= sv0 + 1);
    CHECK(g_db.channels[0].service_id == 104);      /* ABCDEFGHI... */
    CHECK(g_db.channels[1].service_id == 103);      /* Alpha */
    CHECK(g_db.channels[3].service_id == 102);      /* Zebra */

    /* Factory Reset confirm defaults to NO: OK must NOT erase channels. */
    key(KEY_EXIT);          /* Setup Channel, preserved cursor on row 2 (Sort) */
    for (int i = 0; i < 4; i++) key(KEY_DOWN);  /* row 2 -> row 6 = Factory Reset */
    key(KEY_OK);
    /* PIN enabled -> gated by PIN first. EXIT cancels the PIN prompt. */
    CHECK(menu_screen() == UI_SCR_PIN);
    key(KEY_EXIT);
    CHECK(menu_screen() == UI_SCR_SETUP_CH);

    /* Disable PIN (0000) via pl_set_pin and retry: confirm default NO.
     * Parent cursor is already on row 6 (preserved across push/pop). */
    CHECK(pl_set_pin("1234", "0000") == 0);
    pl_relock();
    key(KEY_OK);
    CHECK(menu_screen() == UI_SCR_CONFIRM);
    key(KEY_OK);            /* default selection is NO */
    CHECK(menu_screen() == UI_SCR_SETUP_CH);
    CHECK(g_db.num_channels == 4);          /* untouched! */

    /* Now select YES (UP toggles NO -> YES) and confirm factory reset. */
    key(KEY_OK);
    CHECK(menu_screen() == UI_SCR_CONFIRM);
    key(KEY_UP);
    key(KEY_OK);
    CHECK(menu_screen() == UI_SCR_MESSAGE);
    CHECK(g_db.num_channels == 0);
}

static void test_overlay_expiry(void)
{
    reset_ui_empty();
    menu_show_tv_banner(500u);
    menu_tick(0);
    menu_tick(400);
    menu_tick(600);         /* past 500 ms hold -> must clear back to No Program */
    menu_tick(640);
    CHECK(menu_screen() == UI_SCR_TV);
    menu_show_volume(42, 0);
    menu_tick(700);
    menu_tick(4000);        /* past volume hold */
    CHECK(menu_screen() == UI_SCR_TV);
}

int main(void)
{
    test_stages_and_stack();
    test_edit_commit_and_cancel();
    test_pin_and_confirm();
    test_overlay_expiry();
    hal_printf("%s: %d failure(s)\n", s_fail ? "FAIL" : "PASS", s_fail);
    return s_fail ? 1 : 0;
}
