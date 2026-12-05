/* menu_engine.h — hierarchical OSD menu and UI state machine.
 *
 * Owns Stage 2 (Live TV / "No Signal / No Program Found"), Stage 3 (Main Menu
 * overlay: Installation, Setup Channel, Network Tools, USB) and Stage 4 (all
 * sub-screens, dialogs, text input, live scan/ping/upgrade progress).
 *
 * Design contract:
 *   - Non-blocking: long work (satellite scan, Wi-Fi DHCP wait, ping probes)
 *     advances inside menu_tick(now_ms) from the cooperative scheduler, so IR
 *     keys and demux are never starved.
 *   - Screen stack (depth 8) preserves each parent screen's cursor and scroll
 *     offset. EXIT / BACK (0x45) pops one level; from the root it restores TV.
 *   - Every screen is fully operable with ONLY the five verified scancodes:
 *     MENU (0x09), UP (0x40), DOWN (0x19), OK (0x44), EXIT (0x45). Value rows
 *     enter an amber "edit" mode on OK where UP/DOWN change the value, OK
 *     commits and EXIT cancels the edit without leaving the screen.
 *   - Destructive actions (OTA flash, delete channel/all, purge scrambled,
 *     restore DB) go through a confirmation dialog whose default focus is NO.
 */
#ifndef MENU_ENGINE_H
#define MENU_ENGINE_H

#include <stdint.h>
#include "drivers/driver_ir.h"

#define MENU_STACK_DEPTH    8

typedef enum {
    UI_SCR_TV = 0,
    UI_SCR_MAIN_MENU,

    /* 1. Installation */
    UI_SCR_INSTALL,
    UI_SCR_SAT_SEARCH,
    UI_SCR_SCAN_PROGRESS,
    UI_SCR_TP_LIST,
    UI_SCR_TP_EDIT,
    UI_SCR_DISEQC,

    /* 2. Setup Channel */
    UI_SCR_SETUP_CH,
    UI_SCR_CH_EDIT,
    UI_SCR_CH_ACTION,
    UI_SCR_FAVORITES,
    UI_SCR_CH_SORT,

    /* 3. Network Tools */
    UI_SCR_NETWORK,
    UI_SCR_NET_IP,
    UI_SCR_NET_PING,
    UI_SCR_NET_WIFI,
    UI_SCR_NET_WEB,

    /* 4. USB */
    UI_SCR_USB,
    UI_SCR_USB_BACKUP,
    UI_SCR_USB_UPGRADE,
    UI_SCR_OTA_PROGRESS,

    /* Overlays & shared screens */
    UI_SCR_CH_LIST,
    UI_SCR_SYSINFO,
    UI_SCR_KEYBOARD,
    UI_SCR_PIN,             /* 4-digit PIN verification / change */
    UI_SCR_CONFIRM,
    UI_SCR_MESSAGE,
} ui_screen_t;

/* Host services supplied by main.c — keeps menu_engine decoupled from the
 * global event loop and unit-testable on a PC with a mock host. */
typedef struct {
    int  (*tune_channel)(int idx, int user_initiated);
    int  (*current_channel)(void);          /* -1 when nothing is tuned */
    void (*resync_channel)(void);           /* re-resolve tuned idx after edits */
    void (*show_tv_banner)(uint32_t hold_ms);
    void (*rebuild_filter)(void);           /* re-run fta_init on view filter   */
    void (*save_db)(void);
    void (*request_reboot)(void);
} menu_host_ops_t;

void        menu_engine_init(const menu_host_ops_t *ops);
void        menu_enter_tv(void);            /* Stage 2 entry (after boot splash) */
void        menu_open_main(void);           /* Stage 3 entry (MENU from TV)      */
void        menu_toggle_main(void);
void        menu_back(void);                /* Stage 4 EXIT / BACK               */
void        menu_close_all(void);
void        menu_open_channel_list(void);
void        menu_open_system_info(void);
void        menu_show_tv_banner(uint32_t hold_ms);
void        menu_show_volume(unsigned vol, int muted);
void menu_notify(const char *title, const char *line1, const char *line2);
/* Prompt for PIN before tuning a locked channel; on success unlocks the
 * session via pl_unlock_session() and tunes. No-op when PIN is disabled. */
void menu_request_channel_pin(int ch_idx);

void        menu_handle_key(uint16_t key);
void        menu_tick(uint32_t now_ms);     /* call ~20..50 ms from scheduler    */
void        menu_invalidate(void);
void        menu_render_if_dirty(void);

int         menu_is_open(void);             /* 0 in TV mode, 1 in menu/dialog    */
ui_screen_t menu_screen(void);              /* top of stack                      */
int         menu_scan_active(void);
const char *menu_screen_name(ui_screen_t s);

#endif /* MENU_ENGINE_H */
