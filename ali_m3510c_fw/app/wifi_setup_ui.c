#include "app/wifi_setup_ui.h"
#include "drivers/hal_osd.h"
#include "drivers/hal_ali3510c.h"
#include "drivers/driver_ir.h"
#include "os/libc_min.h"

/* Three keyboard rows; the last cell of row 2 and row 3 are the space, delete and
 * OK keys. Keeping it to 32 cells total means the cursor logic stays trivial. */
static const char k_rows[3][12] = {
    { '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '_', '_' },
    { 'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '_', '_' },
    { 'a', 's', 'd', 'f', 'g', 'h', 'j', 'k', 'l', '_', '_', '_' },
};
#define KB_COLS 12
#define KB_ROWS 3
#define KB_DEL_CELL  (KB_ROWS * KB_COLS)        /* 36: delete */
#define KB_OK_CELL   (KB_ROWS * KB_COLS + 1)    /* 37: accept */
#define KB_CELLS     38

static char cell_char(int cell)
{
    if (cell == KB_DEL_CELL) return '\b';
    if (cell == KB_OK_CELL) return '\r';
    if (cell < 0 || cell >= KB_ROWS * KB_COLS) return 0;
    char c = k_rows[cell / KB_COLS][cell % KB_COLS];
    return (c == '_') ? 0 : c;
}

int wifiui_scan(wifiui_t *ui)
{
    if (!ui) return -1;
    memset(ui, 0, sizeof *ui);
    int n = net_wifi_scan(ui->aps, WIFIUI_MAX_APS);
    ui->count = (n > 0) ? n : 0;
    if (n < 0) hal_printf("[wifi] scan failed (%d) — no stack or no adapter\n", n);
    return ui->count;
}

int wifiui_draw_list(const wifiui_t *ui)
{
    if (!ui) return -1;
    osd_clear(COLOR_TRANSPARENT);
    osd_panel(2, 2, 86, 30, COLOR_CYAN);
    osd_text(4, 2, "Wireless network setup", COLOR_WHITE, COLOR_DARKBLUE);

    if (ui->count == 0) {
        osd_text(6, 6, "No networks found. Press SAT to rescan.", COLOR_YELLOW, COLOR_DARKBLUE);
        osd_commit();
        return 0;
    }
    for (int i = 0; i < ui->count && i < 14; i++) {
        uint16_t fg = (i == ui->sel) ? COLOR_BLACK : COLOR_WHITE;
        uint16_t bg = (i == ui->sel) ? COLOR_CYAN : COLOR_DARKBLUE;
        osd_fill_rect(4 * 8, (5 + i) * 16, 60 * 8, 16, bg);
        osd_textf(4, 5 + i, fg, bg, "%c %-24s %3d dBm%s",
                  (i == ui->sel) ? '>' : ' ', ui->aps[i].ssid,
                  ui->aps[i].rssi_dbm ? -(int)ui->aps[i].rssi_dbm : 0,
                  ui->aps[i].secure ? " *" : "");
    }
    osd_text(4, 20, "UP/DOWN select   OK connect   EXIT back", COLOR_GREY, COLOR_DARKBLUE);
    osd_commit();
    return 0;
}

int wifiui_navigate(wifiui_t *ui, int key)
{
    if (!ui) return -1;
    switch (key) {
    case KEY_UP:   if (ui->count) ui->sel = (ui->sel + ui->count - 1) % ui->count; return 0;
    case KEY_DOWN: if (ui->count) ui->sel = (ui->sel + 1) % ui->count; return 0;
    case KEY_OK:
        if (!ui->count) return -2;
        memcpy(ui->chosen_ssid, ui->aps[ui->sel].ssid, sizeof ui->chosen_ssid);
        ui->chosen_ssid[sizeof ui->chosen_ssid - 1] = '\0';
        return 1;
    default: return -3;
    }
}

void wifiui_keyboard_draw(const char *title, const char *text, int cursor, int show_text)
{
    osd_clear(COLOR_TRANSPARENT);
    osd_panel(2, 2, 86, 30, COLOR_CYAN);
    osd_text(4, 2, title ? title : "Enter password", COLOR_WHITE, COLOR_DARKBLUE);

    if (show_text) {
        /* Show the last 28 characters so the field never overflows the panel. */
        size_t n = strlen(text);
        const char *shown = (n > 28) ? text + (n - 28) : text;
        osd_fill_rect(4 * 8, 4 * 16, 40 * 8, 16, COLOR_BLACK);
        osd_textf(4, 4, COLOR_WHITE, COLOR_BLACK, "%s%c", shown,
                  (cursor == KB_OK_CELL) ? '_' : ' ');
    }

    for (int cell = 0; cell < KB_CELLS; cell++) {
        int col = cell % KB_COLS;
        int row = cell / KB_COLS;
        if (cell == KB_DEL_CELL) { col = 0; row = 3; }
        if (cell == KB_OK_CELL)  { col = 4; row = 3; }
        int x = (6 + col * 2) * 8;
        int y = (8 + row) * 16;
        int sel = (cursor == cell);
        osd_fill_rect(x, y, 2 * 8, 16, sel ? COLOR_CYAN : COLOR_DARKBLUE);
        if (cell == KB_DEL_CELL) {
            osd_text(6 + col * 2, 8 + row, "DEL", sel ? COLOR_BLACK : COLOR_WHITE,
                     sel ? COLOR_CYAN : COLOR_DARKBLUE);
        } else if (cell == KB_OK_CELL) {
            osd_text(6 + col * 2, 8 + row, "OK", sel ? COLOR_BLACK : COLOR_WHITE,
                     sel ? COLOR_CYAN : COLOR_DARKBLUE);
        } else {
            char c = cell_char(cell);
            if (c) osd_draw_char(6 + col * 2, 8 + row, c,
                                 sel ? COLOR_BLACK : COLOR_WHITE,
                                 sel ? COLOR_CYAN : COLOR_DARKBLUE);
        }
    }
    osd_text(4, 20, "Arrows move   OK pick   EXIT cancel", COLOR_GREY, COLOR_DARKBLUE);
    osd_commit();
}

int wifiui_password_screen(const char *ssid, char *out, size_t cap, wifiui_key_fn get_key)
{
    if (!ssid || !out || cap < 8 || !get_key) return -1;
    char text[WIFIUI_PASS_MAX];
    text[0] = '\0';
    size_t len = 0;
    int cursor = 0;

    for (;;) {
        wifiui_keyboard_draw(ssid, text, cursor, 1);
        int key = 0;
        while ((key = get_key()) == 0) {
            hal_delay_ms(20);
            net_poll();
        }
        int col = cursor % KB_COLS;
        int row = cursor / KB_COLS;

        switch (key) {
        case KEY_LEFT:  cursor = (cursor == 0) ? KB_CELLS - 1 : cursor - 1; break;
        case KEY_RIGHT: cursor = (cursor + 1) % KB_CELLS; break;
        case KEY_UP:
            if (row > 0) cursor = (row - 1) * KB_COLS + col;
            break;
        case KEY_DOWN:
            if (row < KB_ROWS) cursor = (row + 1) * KB_COLS + col;
            break;
        case KEY_EXIT:  return -2;
        case KEY_OK: {
            char c = cell_char(cursor);
            if (cursor == KB_OK_CELL) {
                if (len < cap - 1) {
                    memcpy(out, text, len);
                    out[len] = '\0';
                    return 0;
                }
                return -3;
            } else if (cursor == KB_DEL_CELL) {
                if (len) { len--; text[len] = '\0'; }
            } else if (c && len + 1 < sizeof text) {
                text[len++] = c;
                text[len] = '\0';
            }
            break;
        }
        default:
            break;
        }
    }
}

int wifiui_connect(const char *ssid, const char *pass)
{
    osd_clear(COLOR_TRANSPARENT);
    osd_panel(2, 2, 86, 12, COLOR_CYAN);
    osd_textf(4, 4, COLOR_WHITE, COLOR_DARKBLUE, "Connecting to %s ...", ssid ? ssid : "?");
    osd_commit();

    int r = net_wifi_connect(ssid, pass);
    if (r != 0) {
        osd_text(4, 6, "Connection failed. Check the password.", COLOR_RED, COLOR_DARKBLUE);
        osd_commit();
        hal_delay_ms(2500);
        return r;
    }

    uint32_t t0 = hal_millis();
    while ((hal_millis() - t0) < 15000u) {
        net_poll();
        if (net_link_up()) break;
        hal_delay_ms(100);
    }

    uint32_t ip = net_local_ip();
    if (ip) {
        osd_textf(4, 6, COLOR_GREEN, COLOR_DARKBLUE, "Connected: %u.%u.%u.%u",
                  (unsigned)(ip >> 24) & 0xFFu, (unsigned)(ip >> 16) & 0xFFu,
                  (unsigned)(ip >> 8) & 0xFFu, (unsigned)ip & 0xFFu);
        osd_commit();
        hal_delay_ms(2000);
        return 0;
    }
    osd_text(4, 6, "No IP address (DHCP timeout).", COLOR_RED, COLOR_DARKBLUE);
    osd_commit();
    hal_delay_ms(2500);
    return -4;
}

int wifiui_status_screen(void)
{
    uint32_t ip = net_local_ip();
    osd_clear(COLOR_TRANSPARENT);
    osd_panel(2, 2, 86, 10, COLOR_CYAN);
    osd_text(4, 2, "Network status", COLOR_WHITE, COLOR_DARKBLUE);
    osd_textf(4, 4, COLOR_WHITE, COLOR_DARKBLUE, "Link: %s", net_state_name());
    osd_textf(4, 5, COLOR_WHITE, COLOR_DARKBLUE, "IP:   %u.%u.%u.%u",
              (unsigned)(ip >> 24) & 0xFFu, (unsigned)(ip >> 16) & 0xFFu,
              (unsigned)(ip >> 8) & 0xFFu, (unsigned)ip & 0xFFu);
    osd_commit();
    return 0;
}
