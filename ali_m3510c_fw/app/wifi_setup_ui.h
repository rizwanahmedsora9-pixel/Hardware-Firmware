/* Wi-Fi setup screens: scan list, on-screen keyboard, connection status.
 *
 * The screens are drawn with the same OSD primitives as the rest of the UI and
 * take keys from a callback, so they can be driven by the IR remote on the box or
 * by a scripted key sequence in a test — no hardware in the loop.
 */
#ifndef WIFI_SETUP_UI_H
#define WIFI_SETUP_UI_H

#include <stdint.h>
#include <stddef.h>
#include "net/net_lwip_glue.h"

#define WIFIUI_MAX_APS      16
#define WIFIUI_PASS_MAX     64

typedef struct {
    net_ap_t aps[WIFIUI_MAX_APS];
    int      count;
    int      sel;
    char     chosen_ssid[33];
} wifiui_t;

typedef int (*wifiui_key_fn)(void);        /* returns an ir_key_t, 0 = none */

int  wifiui_scan(wifiui_t *ui);
int  wifiui_draw_list(const wifiui_t *ui);
int  wifiui_navigate(wifiui_t *ui, int key);
int  wifiui_password_screen(const char *ssid, char *out, size_t cap, wifiui_key_fn get_key);
int  wifiui_connect(const char *ssid, const char *pass);
int  wifiui_status_screen(void);
void wifiui_keyboard_draw(const char *title, const char *text, int cursor, int show_text);

#endif /* WIFI_SETUP_UI_H */
