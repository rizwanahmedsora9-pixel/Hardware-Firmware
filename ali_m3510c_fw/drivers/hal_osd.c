#include "drivers/hal_osd.h"
#include "drivers/hal_osd_font.h"
#include "drivers/hal_ali3510c.h"
#include "os/libc_min.h"
#include "os/osal.h"

#include <stdarg.h>

/* First object in RAM_DMA => fixed address 0x81C00000 (asserted in osd_init). */
static uint16_t s_fb[OSD_W * OSD_H]
    __attribute__((section(".dma_buffers.osd"), aligned(32)));

static int s_ready;

uint16_t *osd_framebuffer(void) { return s_fb; }

int osd_init(void)
{
    if ((uintptr_t)s_fb != 0x81C00000u) {
        /* A silent mismatch here shows up as a scrambled picture, so say it out
         * loud instead of pretending the linker did the right thing. */
        hal_printf("[osd] framebuffer at %p, expected 0x81C00000\n", (void *)s_fb);
        return -1;
    }
    osd_clear(COLOR_TRANSPARENT);
    REG32(OSD_CTRL_FB_ADDR) = DMA_ADDR((uintptr_t)s_fb);
    REG32(OSD_CTRL_STRIDE)  = OSD_W * 2u;
    REG32(OSD_CTRL_ENABLE)  = 0;        /* engine stays off until main() asks */
    s_ready = 1;
    return 0;
}

void osd_commit(void)
{
    if (!s_ready) return;
    REG32(OSD_CTRL_ENABLE) = 1u;
}

void osd_putpixel(int x, int y, uint16_t color)
{
    if ((unsigned)x >= OSD_W || (unsigned)y >= OSD_H) return;
    s_fb[y * OSD_W + x] = color;
}

void osd_hline(int x, int y, int w, uint16_t color)
{
    if ((unsigned)y >= OSD_H) return;
    if (x < 0) { w += x; x = 0; }
    if (x + w > OSD_W) w = OSD_W - x;
    for (int i = 0; i < w; i++) s_fb[y * OSD_W + x + i] = color;
}

void osd_vline(int x, int y, int h, uint16_t color)
{
    if ((unsigned)x >= OSD_W) return;
    if (y < 0) { h += y; y = 0; }
    if (y + h > OSD_H) h = OSD_H - y;
    for (int i = 0; i < h; i++) s_fb[(y + i) * OSD_W + x] = color;
}

void osd_fill_rect(int x, int y, int w, int h, uint16_t color)
{
    for (int i = 0; i < h; i++) osd_hline(x, y + i, w, color);
}

void osd_frame_rect(int x, int y, int w, int h, uint16_t color)
{
    if (w < 2 || h < 2) return;
    osd_hline(x, y, w, color);
    osd_hline(x, y + h - 1, w, color);
    osd_vline(x, y, h, color);
    osd_vline(x + w - 1, y, h, color);
}

void osd_clear(uint16_t color)
{
    /* Transparent means "let video show through", which for a linear buffer is
     * just the alpha bit cleared. */
    for (int i = 0; i < OSD_W * OSD_H; i++) s_fb[i] = color;
}

void osd_draw_char(int col, int row, char ch, uint16_t fg, uint16_t bg)
{
    unsigned code = (unsigned char)ch;
    if (code < OSD_FONT_FIRST || code > OSD_FONT_LAST) code = '?';
    const uint8_t *glyph = &osd_font_8x16[(code - OSD_FONT_FIRST) * OSD_FONT_H];
    int px = col * OSD_FONT_W;
    int py = row * OSD_FONT_H;
    for (int y = 0; y < OSD_FONT_H; y++) {
        uint8_t bits = glyph[y];
        for (int x = 0; x < OSD_FONT_W; x++)
            s_fb[(py + y) * OSD_W + px + x] = (bits & (0x80u >> x)) ? fg : bg;
    }
}

void osd_text(int col, int row, const char *s, uint16_t fg, uint16_t bg)
{
    if (!s) return;
    for (; *s && col < OSD_TXT_COLS; s++, col++) osd_draw_char(col, row, *s, fg, bg);
}

void osd_text_center(int row, const char *s, uint16_t fg, uint16_t bg)
{
    if (!s) return;
    int len = (int)strlen(s);
    int col = (OSD_TXT_COLS - len) / 2;
    if (col < 0) col = 0;
    osd_text(col, row, s, fg, bg);
}

void osd_textf(int col, int row, uint16_t fg, uint16_t bg, const char *fmt, ...)
{
    char line[64];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    osd_text(col, row, line, fg, bg);
}

void osd_progress(int col, int row, int width_chars, int pct, uint16_t fg, uint16_t bg)
{
    if (width_chars <= 0) return;
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    int cells = width_chars * 2;
    int fill = cells * pct / 100;
    int y = row * OSD_FONT_H + OSD_FONT_H / 2 - 2;
    int x0 = col * OSD_FONT_W;
    osd_fill_rect(x0, y, cells * (OSD_FONT_W / 2), 4, bg);
    osd_fill_rect(x0, y, fill * (OSD_FONT_W / 2), 4, fg);
}

void osd_panel(int col, int row, int cols, int rows, uint16_t title_fg)
{
    int x = col * OSD_FONT_W, y = row * OSD_FONT_H;
    int w = cols * OSD_FONT_W, h = rows * OSD_FONT_H;
    osd_fill_rect(x, y, w, h, COLOR_DARKBLUE);
    osd_frame_rect(x, y, w, h, title_fg);
    osd_hline(x + 2, y + OSD_FONT_H + 2, w - 4, title_fg);
}

void osd_banner(const char *line1, const char *line2, uint32_t hold_ms)
{
    osd_clear(COLOR_TRANSPARENT);
    osd_fill_rect(0, 200, OSD_W, 120, COLOR_DARKBLUE);
    osd_hline(0, 200, OSD_W, COLOR_CYAN);
    osd_hline(0, 319, OSD_W, COLOR_CYAN);
    if (line1) osd_text_center(14, line1, COLOR_WHITE, COLOR_DARKBLUE);
    if (line2) osd_text_center(16, line2, COLOR_YELLOW, COLOR_DARKBLUE);
    osd_commit();
    hal_delay_ms(hold_ms);
}

int osd_dump_pgm(const char *path)
{
    /* Host-only helper: no fopen in the freestanding tree, so this writes with
     * the tiny syscall shim that os/osal provides under __linux__. */
    return osal_write_file_pgm(path, s_fb, OSD_W, OSD_H);
}
