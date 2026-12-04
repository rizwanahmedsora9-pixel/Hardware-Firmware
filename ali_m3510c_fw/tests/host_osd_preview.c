/* Render the OSD screens on a PC so the layout and the generated 8x16 font can be
 * checked without powering a box. Writes 8-bit PGM files (`make preview` then
 * converts them to PNG).
 *
 * osd_init() fails on a PC by design (the framebuffer is not at 0x81C00000), and
 * that failure is reported and then ignored: the drawing code below does not need
 * the display engine, only the buffer.
 */
#include "drivers/hal_osd.h"
#include "drivers/hal_ali3510c.h"
#include "app/flash_db.h"
#include "os/libc_min.h"
#include "os/osal.h"

static void screen_tv_with_banner(void)
{
    osd_clear(COLOR_TRANSPARENT);
    osd_fill_rect(0, 0, OSD_W, 22, COLOR_DARKBLUE);
    osd_textf(1, 0, COLOR_WHITE, COLOR_DARKBLUE, "CH 12  PTV News");
    osd_textf(38, 0, COLOR_GREEN, COLOR_DARKBLUE, "LOCK 14.2 dB");
    osd_textf(64, 0, COLOR_WHITE, COLOR_DARKBLUE, "VOL 60%%");

    osd_fill_rect(0, 200, OSD_W, 120, COLOR_DARKBLUE);
    osd_hline(0, 200, OSD_W, COLOR_CYAN);
    osd_hline(0, 319, OSD_W, COLOR_CYAN);
    osd_text_center(14, "Paksat 1R  38.0E", COLOR_WHITE, COLOR_DARKBLUE);
    osd_text_center(16, "3727 H  27500  3/4  DVB-S2", COLOR_YELLOW, COLOR_DARKBLUE);
    osd_text_center(18, "20:15 - 21:00  News At Eight", COLOR_GREY, COLOR_DARKBLUE);
}

static void screen_menu(void)
{
    osd_clear(COLOR_TRANSPARENT);
    osd_panel(2, 2, 60, 22, COLOR_CYAN);
    osd_text(4, 2, "Main menu", COLOR_WHITE, COLOR_DARKBLUE);
    const char *items[] = {
        "1  Scan satellites", "2  Channel list", "3  Channel editor",
        "4  EPG", "5  Wireless setup", "6  USB backup / restore",
        "7  System information", "8  Parental lock",
    };
    for (int i = 0; i < 8; i++)
        osd_text(4, 4 + i, items[i], i == 0 ? COLOR_YELLOW : COLOR_WHITE, COLOR_DARKBLUE);
    osd_text(4, 18, "EXIT returns to TV", COLOR_GREY, COLOR_DARKBLUE);
}

static void screen_scan(void)
{
    osd_clear(COLOR_TRANSPARENT);
    osd_panel(2, 2, 86, 12, COLOR_CYAN);
    osd_text(4, 2, "Blind scan in progress", COLOR_WHITE, COLOR_DARKBLUE);
    osd_progress(4, 4, 70, 43, COLOR_GREEN, COLOR_DARKGREY);
    osd_textf(4, 6, COLOR_WHITE, COLOR_DARKBLUE,
              "43%%   3820 MHz   tps 11   channels 148");
    osd_text(4, 8, "EXIT aborts, results are kept", COLOR_GREY, COLOR_DARKBLUE);
    osd_textf(4, 10, COLOR_GREY, COLOR_DARKBLUE, "Grey 0123456789 !\"#$%%&'()*+,-./:;<=>?@");
}

int main(int argc, char **argv)
{
    const char *base = (argc > 1) ? argv[1] : "build/osd_preview.pgm";
    char path[256];

    (void)osd_init();      /* expected to fail off-target; the buffer is what matters */

    screen_tv_with_banner();
    snprintf(path, sizeof path, "%s-tv.pgm", base);
    osal_write_file_pgm(path, osd_framebuffer(), OSD_W, OSD_H);

    screen_menu();
    snprintf(path, sizeof path, "%s-menu.pgm", base);
    osal_write_file_pgm(path, osd_framebuffer(), OSD_W, OSD_H);

    screen_scan();
    snprintf(path, sizeof path, "%s-scan.pgm", base);
    osal_write_file_pgm(path, osd_framebuffer(), OSD_W, OSD_H);

    hal_printf("wrote %s-{tv,menu,scan}.pgm\n", base);
    return 0;
}
