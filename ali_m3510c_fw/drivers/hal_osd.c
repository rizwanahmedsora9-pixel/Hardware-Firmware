/* Low-level OSD framebuffer driver for the ALi M3510C (720x576 ARGB1555).
 *
 * The linker places s_fb first in .dma_buffers.osd, which starts at 0x81C00000
 * (checked by tools/verify_image.py and re-checked at runtime in osd_init()).
 * On MIPS we never dereference s_fb directly: KSEG0_TO_KSEG1(s_fb) = 0xA1C00000
 * is the uncached alias of the same physical DRAM (0x01C00000), so every store
 * reaches memory immediately without D-cache writeback instructions.
 */
#include "drivers/hal_osd.h"
#include "drivers/hal_osd_font.h"
#include "drivers/hal_ali3510c.h"
#include "os/libc_min.h"
#include "os/osal.h"

#include <stdarg.h>

/* First object in RAM_DMA => link address 0x81C00000, uncached alias 0xA1C00000. */
static uint16_t s_fb[OSD_W * OSD_H]
    __attribute__((section(".dma_buffers.osd"), aligned(32)));
/* C3503 GMA layer-0 display-list head, immediately after the framebuffer. */
static uint32_t s_gma_head[GMA_HEAD_BYTES / sizeof(uint32_t)]
    __attribute__((section(".dma_buffers.gma"), aligned(32)));

static int s_ready;

/* Uncached CPU view of the framebuffer. */
static inline volatile uint16_t *fb(void)
{
#if defined(__mips__)
    return (volatile uint16_t *)(uintptr_t)KSEG0_TO_KSEG1((uint32_t)(uintptr_t)s_fb);
#else
    return (volatile uint16_t *)s_fb;
#endif
}

uint16_t *osd_framebuffer(void) { return (uint16_t *)fb(); }
int       osd_is_ready(void)    { return s_ready; }

int osd_init(void)
{
#if defined(__mips__)
    uintptr_t kseg1 = (uintptr_t)fb();
    if ((uint32_t)(uintptr_t)s_fb != OSD_FB_KSEG0_ADDR || kseg1 != OSD_FB_KSEG1_ADDR) {
        /* A silent mismatch here shows up as a black or torn picture, so say it
         * out loud instead of pretending the linker did the right thing. */
        hal_printf("[osd] fb KSEG0 %p KSEG1 %p, expected 0x%08X / 0x%08X\n",
                   (void *)s_fb, (void *)kseg1,
                   (unsigned)OSD_FB_KSEG0_ADDR, (unsigned)OSD_FB_KSEG1_ADDR);
        return -1;
    }
#endif
    osd_clear(COLOR_TRANSPARENT);
    /* C3503 GMA layer-0 head: enable/format/signature, palette, window,
     * bitmap dimensions, alpha/pitch, next-head, bitmap address. This layout
     * follows AliSimulator's C3503-family parser; it is not a silicon claim. */
#if defined(__mips__)
    volatile uint32_t *head = (volatile uint32_t *)(uintptr_t)
        KSEG0_TO_KSEG1((uint32_t)(uintptr_t)s_gma_head);
#else
    volatile uint32_t *head = s_gma_head;
#endif
    uintptr_t head_kseg0 = (uintptr_t)s_gma_head;
    head[0] = GMA_HEAD_SIGNATURE | (GMA_HEAD_FORMAT_ARGB1555 << 4) | 1u;
    head[1] = 0; /* no palette for packed ARGB1555 */
    head[2] = ((OSD_W - 1u) << 16);
    head[3] = ((OSD_H - 1u) << 16);
    head[4] = OSD_W | (OSD_H << 16);
    head[5] = 0x0Fu | (OSD_STRIDE_BYTES << 16); /* alpha, pitch in bytes */
    head[6] = 0; /* end of head chain */
    head[7] = DMA_ADDR((uintptr_t)s_fb);
    head[8] = 0;
    head[9] = 0;
    REG32(GMA_LAYER0_HEAD) = DMA_ADDR(head_kseg0);
    REG32(GMA_LAYER0_CTRL) = 1u; /* layer enable */
    s_ready = 1;
    hal_printf("[osd] 720x576 ARGB1555 fb uncached 0x%08X dma 0x%08X\n",
               (unsigned)OSD_FB_KSEG1_ADDR, (unsigned)DMA_ADDR((uintptr_t)s_fb));
    return 0;
}

void osd_commit(void)
{
    if (!s_ready) return;
    /* Compiler barrier: no pixel store may be reordered past the enable write. */
    __asm__ volatile("" ::: "memory");
    REG32(GMA_LAYER0_CTRL) = 1u;
}

void osd_putpixel(int x, int y, uint16_t color)
{
    if ((unsigned)x >= (unsigned)OSD_W || (unsigned)y >= (unsigned)OSD_H) return;
    fb()[y * OSD_W + x] = color;
}

uint16_t osd_getpixel(int x, int y)
{
    if ((unsigned)x >= (unsigned)OSD_W || (unsigned)y >= (unsigned)OSD_H) return COLOR_TRANSPARENT;
    return fb()[y * OSD_W + x];
}

/* Fill a clipped span with 32-bit stores wherever alignment allows: on an
 * uncached KSEG1 bus each transaction has real cost, so halving the store count
 * on full-screen clears and wide bars matters. Little-endian: replicating the
 * 16-bit pixel into both halves of a word preserves pixel order. */
void osd_hline(int x, int y, int w, uint16_t color)
{
    if ((unsigned)y >= (unsigned)OSD_H || w <= 0) return;
    if (x < 0) { w += x; x = 0; }
    if (x >= OSD_W || w <= 0) return;
    if (x + w > OSD_W) w = OSD_W - x;
    if (w <= 0) return;

    volatile uint16_t *p = &fb()[y * OSD_W + x];
    if (((uintptr_t)p & 2u) && w > 0) { *p++ = color; w--; }
    if (w >= 2) {
        uint32_t pair = (uint32_t)color | ((uint32_t)color << 16);
        volatile uint32_t *p32 = (volatile uint32_t *)p;
        int n32 = w >> 1;
        for (int i = 0; i < n32; i++) p32[i] = pair;
        p += n32 * 2;
        w &= 1;
    }
    if (w) *p = color;
}

void osd_vline(int x, int y, int h, uint16_t color)
{
    if ((unsigned)x >= (unsigned)OSD_W || h <= 0) return;
    if (y < 0) { h += y; y = 0; }
    if (y >= OSD_H || h <= 0) return;
    if (y + h > OSD_H) h = OSD_H - y;
    volatile uint16_t *p = &fb()[y * OSD_W + x];
    for (int i = 0; i < h; i++) p[i * OSD_W] = color;
}

void osd_fill_rect(int x, int y, int w, int h, uint16_t color)
{
    if (w <= 0 || h <= 0) return;
    if (y < 0) { h += y; y = 0; }
    if (y >= OSD_H || h <= 0) return;
    if (y + h > OSD_H) h = OSD_H - y;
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
    uint32_t pair = (uint32_t)color | ((uint32_t)color << 16);
    volatile uint32_t *p32 = (volatile uint32_t *)fb();
    for (int i = 0; i < (OSD_W * OSD_H) / 2; i++) p32[i] = pair;
}

/* Blit one 8x16 glyph at pixel position (px, py). When draw_bg is zero only set
 * glyph bits are written, preserving gradients/highlights underneath. Fully
 * clipped so partially off-screen text never writes outside the framebuffer. */
static void blit_glyph_px(int px, int py, char ch, uint16_t fg, uint16_t bg, int draw_bg)
{
    if (px >= OSD_W || py >= OSD_H || px + OSD_FONT_W <= 0 || py + OSD_FONT_H <= 0) return;
    unsigned code = (unsigned char)ch;
    if (code < OSD_FONT_FIRST || code > OSD_FONT_LAST) code = '?';
    const uint8_t *glyph = &osd_font_8x16[(code - OSD_FONT_FIRST) * OSD_FONT_H];

    for (int gy = 0; gy < OSD_FONT_H; gy++) {
        int y = py + gy;
        if ((unsigned)y >= (unsigned)OSD_H) continue;
        uint8_t bits = glyph[gy];
        for (int gx = 0; gx < OSD_FONT_W; gx++) {
            int x = px + gx;
            if ((unsigned)x >= (unsigned)OSD_W) continue;
            if (bits & (0x80u >> gx)) fb()[y * OSD_W + x] = fg;
            else if (draw_bg)       fb()[y * OSD_W + x] = bg;
        }
    }
}

void osd_draw_char(int col, int row, char ch, uint16_t fg, uint16_t bg)
{
    /* Guard cell coordinates before multiplying: negative col/row used to be
     * able to write before/after the framebuffer. */
    if (col < 0 || col >= OSD_TXT_COLS || row < 0 || row >= OSD_TXT_ROWS) return;
    blit_glyph_px(col * OSD_FONT_W, row * OSD_FONT_H, ch, fg, bg, 1);
}

void osd_text(int col, int row, const char *s, uint16_t fg, uint16_t bg)
{
    if (!s || row < 0 || row >= OSD_TXT_ROWS) return;
    if (col < 0) { int skip = -col; while (skip-- > 0 && *s) s++; col = 0; }
    for (; *s && col < OSD_TXT_COLS; s++, col++)
        blit_glyph_px(col * OSD_FONT_W, row * OSD_FONT_H, *s, fg, bg, 1);
}

void osd_text_bg_none(int col, int row, const char *s, uint16_t fg)
{
    if (!s || row < 0 || row >= OSD_TXT_ROWS) return;
    if (col < 0) { int skip = -col; while (skip-- > 0 && *s) s++; col = 0; }
    for (; *s && col < OSD_TXT_COLS; s++, col++)
        blit_glyph_px(col * OSD_FONT_W, row * OSD_FONT_H, *s, fg, 0, 0);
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
    char line[96];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    osd_text(col, row, line, fg, bg);
}

void osd_progress(int col, int row, int width_chars, int pct, uint16_t fg, uint16_t bg)
{
    if (width_chars <= 0 || row < 0 || row >= OSD_TXT_ROWS) return;
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    int width_px = width_chars * OSD_FONT_W;
    int fill_px = width_px * pct / 100;
    int y = row * OSD_FONT_H + OSD_FONT_H / 2 - 2;
    int x0 = col * OSD_FONT_W;
    osd_fill_rect(x0, y, width_px, 4, bg);
    osd_fill_rect(x0, y, fill_px, 4, fg);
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
    (void)hold_ms;      /* never sleep inside a renderer — the caller owns timing */
    osd_clear(COLOR_TRANSPARENT);
    osd_fill_rect(0, 200, OSD_W, 120, COLOR_DARKBLUE);
    osd_hline(0, 200, OSD_W, COLOR_CYAN);
    osd_hline(0, 319, OSD_W, COLOR_CYAN);
    if (line1) osd_text_center(14, line1, COLOR_WHITE, COLOR_DARKBLUE);
    if (line2) osd_text_center(16, line2, COLOR_YELLOW, COLOR_DARKBLUE);
    osd_commit();
}

int osd_dump_pgm(const char *path)
{
    return osal_write_file_pgm(path, osd_framebuffer(), OSD_W, OSD_H);
}
