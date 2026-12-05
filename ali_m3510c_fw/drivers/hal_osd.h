/* OSD / framebuffer: 720x576 ARGB1555 (2 bytes/pixel, 810 KiB).
 *
 * Address map (MIPS32 24KEc, no MMU):
 *   physical DRAM bus address : 0x01C00000  (programmed into the display engine)
 *   KSEG0 cached CPU alias    : 0x81C00000  (linker reservation .dma_buffers.osd)
 *   KSEG1 uncached CPU alias  : 0xA1C00000  (every CPU pixel read/write)
 *
 * All drawing goes through KSEG1 (0xA1C00000) on the target on purpose: the
 * display engine DMA-reads the buffer behind the CPU's back, and stores through
 * cached KSEG0 would sit in the D-cache unless explicitly written back. KSEG1
 * is coherent by construction. On hosted builds the buffer is ordinary RAM.
 *
 * Pixel format (little-endian uint16_t):
 *   bit 15     A   1 = opaque OSD pixel, 0 = video shows through
 *   bits 14:10 R   5-bit red
 *   bits  9:5  G   5-bit green
 *   bits  4:0  B   5-bit blue
 *
 * Display path: one GMA layer-0 head points at this buffer. Its register/head
 * contract follows the C3503 path modelled by AliSimulator (layer control/head
 * registers 0xB8006300/0xB8006304; 0x28-byte head in DMA RAM). It is independently
 * verified in AliSimulator, but still UNVERIFIED on physical silicon — see
 * docs/BRINGUP.md §2. Do not treat an emulator-rendered OSD as a hardware test. */
#ifndef HAL_OSD_H
#define HAL_OSD_H

#include <stdint.h>
#include "app/flash_db.h"

#define OSD_W               720
#define OSD_H               576
#define OSD_TXT_COLS        (OSD_W / 8)      /* 90 columns at 8x16  */
#define OSD_TXT_ROWS        (OSD_H / 16)     /* 36 rows at 8x16     */
#define OSD_BPP             2
#define OSD_STRIDE_BYTES    (OSD_W * OSD_BPP)
#define OSD_FB_BYTES        (OSD_W * OSD_H * OSD_BPP)

#define OSD_FB_PHYS_ADDR    0x01C00000UL     /* bus address for DMA          */
#define OSD_FB_KSEG0_ADDR   0x81C00000UL     /* cached link address          */
#define OSD_FB_KSEG1_ADDR   0xA1C00000UL     /* uncached CPU drawing address */

/* AliSimulator's C3503 GMA capture consumes a C3503-family layer head at
 * these CSK-local registers. Physical-register applicability is unverified. */
#define GMA_LAYER0_CTRL     0xB8006300UL
#define GMA_LAYER0_HEAD     0xB8006304UL
#define GMA_HEAD_BYTES      0x28u
#define GMA_HEAD_SIGNATURE  0xAA000000u
#define GMA_HEAD_FORMAT_ARGB1555 0x00000005u

/* Note on transparent text backgrounds: every 16-bit value 0x0000..0xFFFF is a
 * valid ARGB1555 pixel (0xFFFF is opaque white), so "no background fill" cannot
 * be encoded in a uint16_t colour. Use osd_text_bg_none() / osdg_text() with
 * draw_bg = 0 when compositing glyphs over a gradient or highlight bar. */

int       osd_init(void);
uint16_t *osd_framebuffer(void);             /* uncached CPU pointer (KSEG1 on target) */
void      osd_commit(void);                  /* hand the buffer to the display engine */
int       osd_is_ready(void);

/* Raw pixel-space primitives (all clipped to 0..OSD_W-1, 0..OSD_H-1). */
void     osd_clear(uint16_t color);
void     osd_putpixel(int x, int y, uint16_t color);
uint16_t osd_getpixel(int x, int y);
void     osd_fill_rect(int x, int y, int w, int h, uint16_t color);
void     osd_frame_rect(int x, int y, int w, int h, uint16_t color);
void     osd_hline(int x, int y, int w, uint16_t color);
void     osd_vline(int x, int y, int h, uint16_t color);

/* Character-cell text API (8x16 cells). bg == COLOR_TRANSPARENT writes
 * transparent background pixels (legacy behaviour); use osd_text_bg_none() when
 * compositing over an existing gradient/panel without erasing it. */
void osd_draw_char(int col, int row, char ch, uint16_t fg, uint16_t bg);
void osd_text(int col, int row, const char *s, uint16_t fg, uint16_t bg);
void osd_text_bg_none(int col, int row, const char *s, uint16_t fg);
void osd_text_center(int row, const char *s, uint16_t fg, uint16_t bg);
void osd_textf(int col, int row, uint16_t fg, uint16_t bg, const char *fmt, ...)
     __attribute__((format(printf, 5, 6)));
void osd_progress(int col, int row, int width_chars, int pct, uint16_t fg, uint16_t bg);
void osd_panel(int col, int row, int cols, int rows, uint16_t title_fg);

/* Legacy simple banner. Pure draw + commit: deliberately NON-BLOCKING so a
 * caller can never freeze IR scanning inside a drawing helper. hold_ms is kept
 * for source compatibility and ignored. */
void osd_banner(const char *line1, const char *line2, uint32_t hold_ms);

/* Off-target verification: dump the framebuffer as 8-bit PGM (P5). */
int  osd_dump_pgm(const char *path);

#endif /* HAL_OSD_H */
