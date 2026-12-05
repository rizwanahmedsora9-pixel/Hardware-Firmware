/* Render the real firmware OSD screens on a PC (`make preview`) so layout and
 * font changes can be reviewed without a box or the MIPS simulator.
 *
 * Off-target osd_init() uses the static host framebuffer directly (no KSEG1
 * check), so every screen below runs the exact production drawing code. */
#include <stdio.h>
#include "drivers/hal_osd.h"
#include "drivers/osd_graphics.h"
#include "drivers/driver_ch455.h"
#include "app/flash_db.h"
#include "app/menu_engine.h"
#include "app/parental_lock.h"
#include "os/libc_min.h"
#include "os/osal.h"

static void dump(const char *base, const char *name)
{
    char path[256];
    snprintf(path, sizeof path, "%s-%s.pgm", base, name);
    osal_write_file_pgm(path, osd_framebuffer(), OSD_W, OSD_H);

    /* Full-color PPM composited over the same dark #0A1420 backdrop the TV uses
     * behind transparent ARGB1555 pixels, so `convert` yields a faithful PNG. */
    snprintf(path, sizeof path, "%s-%s.ppm", base, name);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", OSD_W, OSD_H);
    const uint16_t *fb = osd_framebuffer();
    for (int i = 0; i < OSD_W * OSD_H; i++) {
        uint16_t c = fb[i];
        uint8_t rgb[3] = { 10, 20, 32 };
        if (c & 0x8000u) {
            unsigned r = (c >> 10) & 31u, g = (c >> 5) & 31u, b = c & 31u;
            rgb[0] = (uint8_t)((r << 3) | (r >> 2));
            rgb[1] = (uint8_t)((g << 3) | (g >> 2));
            rgb[2] = (uint8_t)((b << 3) | (b >> 2));
        }
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

static int  no_tune(int i, int u) { (void)i; (void)u; return 0; }
static int  cur_none(void)        { return -1; }

int main(int argc, char **argv)
{
    const char *base = (argc > 1) ? argv[1] : "build/preview";

    db_factory_defaults();
    pl_init();
    ch455_init();
    osd_init();

    /* Stage 1: boot splash at 65%. */
    osdg_boot_splash(65, "Initializing DVB-S/S2 tuner & DiSEqC...");
    dump(base, "1-splash");

    /* Stages 2-4 via the real menu_engine state machine. */
    menu_host_ops_t ops;
    memset(&ops, 0, sizeof ops);
    ops.tune_channel = no_tune;
    ops.current_channel = cur_none;
    menu_engine_init(&ops);

    menu_enter_tv();
    dump(base, "2-no-program");

    menu_handle_key(KEY_MENU);
    menu_render_if_dirty();
    dump(base, "3-main-menu");

    menu_handle_key(KEY_OK);        /* Installation */
    menu_handle_key(KEY_OK);        /* Satellite Search */
    menu_handle_key(KEY_DOWN);
    menu_handle_key(KEY_OK);        /* edit mode on Search Mode */
    menu_render_if_dirty();
    dump(base, "4-sat-search-edit");

    menu_close_all();
    osdg_keyboard(110, 80, "MyHomeAP", "Wpa2-Secret!", 1, OSDG_KB_OK, 0, 32);
    dump(base, "5-keyboard");

    osd_clear(COLOR_TRANSPARENT);
    osdg_tv_banner("0001  PTV News HD",
                   "Paksat 1R 38.0E  |  3727 H 27500 ksps  DVB-S2",
                   "LOCKED  SNR 14.2 dB  AGC 78%  |  20:15 - 21:00  News At Eight",
                   COLOR_GREEN);
    dump(base, "6-banner");

    hal_printf("wrote %s-{1-splash,2-no-program,3-main-menu,4-sat-search-edit,5-keyboard}.pgm\n", base);
    return 0;
}
