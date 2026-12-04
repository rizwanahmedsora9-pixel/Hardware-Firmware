/* OSD / framebuffer: 720x576 ARGB1555, 810 KiB, uncached DRAM.
 *
 * The buffer is placed by the linker as the FIRST object in RAM_DMA, so it lands
 * exactly at 0x81C00000 — the address the video back-end expects. All drawing is
 * done in cached-free memory on purpose: the display engine reads it behind our
 * back, so a write-back cache would tear the picture.
 *
 * TRUTH LEVEL: geometry and pixel format are the project specification's; the
 * companion register block (OSD_CTRL) has never been read on this board. Drawing
 * is fully testable off-target — that is what `make check` and the PNG dumper in
 * tools/ exercise. */
#ifndef HAL_OSD_H
#define HAL_OSD_H

#include <stdint.h>
#include "app/flash_db.h"

#define OSD_W               720
#define OSD_H               576
#define OSD_TXT_COLS        (OSD_W / 8)      /* 90  */
#define OSD_TXT_ROWS        (OSD_H / 16)     /* 36  */
#define OSD_FB_BYTES        (OSD_W * OSD_H * 2)

#define OSD_CTRL_BASE       0xB8005000UL     /* UNVERIFIED */
#define OSD_CTRL_ENABLE     (OSD_CTRL_BASE + 0x00UL)
#define OSD_CTRL_FB_ADDR    (OSD_CTRL_BASE + 0x04UL)
#define OSD_CTRL_STRIDE     (OSD_CTRL_BASE + 0x08UL)
#define OSD_CTRL_PALETTE    (OSD_CTRL_BASE + 0x10UL)

int      osd_init(void);
uint16_t *osd_framebuffer(void);
void     osd_commit(void);                       /* hand the buffer to the engine */

void osd_clear(uint16_t color);
void osd_putpixel(int x, int y, uint16_t color);
void osd_fill_rect(int x, int y, int w, int h, uint16_t color);
void osd_frame_rect(int x, int y, int w, int h, uint16_t color);
void osd_hline(int x, int y, int w, uint16_t color);
void osd_vline(int x, int y, int h, uint16_t color);

void osd_draw_char(int col, int row, char ch, uint16_t fg, uint16_t bg);
void osd_text(int col, int row, const char *s, uint16_t fg, uint16_t bg);
void osd_text_center(int row, const char *s, uint16_t fg, uint16_t bg);
void osd_textf(int col, int row, uint16_t fg, uint16_t bg, const char *fmt, ...);
void osd_progress(int col, int row, int width_chars, int pct, uint16_t fg, uint16_t bg);
void osd_panel(int col, int row, int cols, int rows, uint16_t title_fg);
void osd_banner(const char *line1, const char *line2, uint32_t hold_ms);

/* Off-target verification: dump the framebuffer as 8-bit PGM (P5). */
int  osd_dump_pgm(const char *path);

#endif /* HAL_OSD_H */
