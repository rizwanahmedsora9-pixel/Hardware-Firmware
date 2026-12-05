/* osd_graphics.c — pixel-space 2D drawing primitives and themed OSD widgets.
 *
 * Built directly on the uncached 720x576 ARGB1555 framebuffer in hal_osd.c.
 * Everything here is integer-only (the 24KEc image is linked -msoft-float with
 * no software FP library), uses no heap, and clips every write to the screen.
 */
#include "drivers/osd_graphics.h"
#include "drivers/hal_osd_font.h"
#include "os/libc_min.h"

#include <stdarg.h>

/* --- default theme -------------------------------------------------------- */

static const osdg_theme_t k_default_theme = {
    .backdrop_top = OSDG_RGB8(10, 22, 44),      /* deep navy splash top       */
    .backdrop_bot = OSDG_RGB8(2, 5, 12),        /* near-black splash bottom   */
    .video_black  = OSDG_RGB8(4, 6, 10),        /* blank video plane estimate */
    .panel_bg     = OSDG_RGB8(17, 27, 45),      /* slate dialog body          */
    .panel_alt    = OSDG_RGB8(24, 37, 59),      /* keybar / unselected cells  */
    .title_top    = OSDG_RGB8(30, 92, 150),     /* title gradient top         */
    .title_bot    = OSDG_RGB8(14, 48, 88),      /* title gradient bottom      */
    .accent       = OSDG_RGB8(0, 208, 224),     /* cyan accent                */
    .accent_dim   = OSDG_RGB8(0, 118, 148),
    .select_top   = OSDG_RGB8(0, 146, 196),     /* focused row gradient       */
    .select_bot   = OSDG_RGB8(0, 102, 148),
    .edit_top     = OSDG_RGB8(214, 142, 16),    /* amber while editing value  */
    .edit_bot     = OSDG_RGB8(164, 96, 6),
    .border       = OSDG_RGB8(62, 90, 126),
    .text         = OSDG_RGB8(236, 242, 250),   /* off-white (low CRT glare)  */
    .text_dim     = OSDG_RGB8(146, 164, 188),
    .text_dark    = OSDG_RGB8(8, 12, 18),
    .ok           = OSDG_RGB8(42, 210, 110),
    .warn         = OSDG_RGB8(255, 188, 48),
    .err          = OSDG_RGB8(232, 72, 72),
    .track        = OSDG_RGB8(10, 18, 32),      /* empty bar track            */
    .shadow       = OSDG_RGB8(0, 0, 0),
};

static osdg_theme_t s_theme;

/* Quarter-wave sine in Q15 (0..32767), angle index i = degrees * 64 / 90.
 * Generated offline as round(sin(i*pi/128)*32767) for i = 0..64. */
static const int16_t k_sin_q15[65] = {
        0,   804,  1608,  2410,  3212,  4011,  4808,  5602,
     6393,  7179,  7962,  8739,  9512, 10278, 11039, 11793,
    12539, 13279, 14010, 14732, 15446, 16151, 16846, 17530,
    18204, 18868, 19519, 20159, 20787, 21403, 22005, 22594,
    23170, 23731, 24279, 24811, 25329, 25832, 26319, 26790,
    27245, 27683, 28105, 28510, 28898, 29268, 29621, 29956,
    30273, 30571, 30852, 31113, 31356, 31580, 31785, 31971,
    32137, 32285, 32412, 32521, 32609, 32678, 32728, 32757,
    32767,
};

/* sin(deg) in Q15 for any integer angle (positive or negative). */
static int32_t sin_q15(int deg)
{
    int a = deg % 360;
    if (a < 0) a += 360;
    int sign = 1;
    if (a >= 180) { a -= 180; sign = -1; }
    if (a > 90) a = 180 - a;
    /* Linear interpolation in 1/64ths of 90 degrees (1.40625 deg steps). */
    int idx = (a * 64) / 90;
    int rem = (a * 64) % 90;
    if (idx >= 64) return sign * 32767;
    int32_t v = k_sin_q15[idx] +
                ((int32_t)(k_sin_q15[idx + 1] - k_sin_q15[idx]) * rem) / 90;
    return sign * v;
}

static int32_t cos_q15(int deg) { return sin_q15(deg + 90); }

static int clamp_int(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

/* --- colour helpers ------------------------------------------------------- */

uint16_t osdg_rgb555(unsigned r5, unsigned g5, unsigned b5)
{
    return (uint16_t)(OSD_ALPHA | ((r5 & 0x1Fu) << 10) |
                      ((g5 & 0x1Fu) << 5) | (b5 & 0x1Fu));
}

uint16_t osdg_rgb(uint8_t r, uint8_t g, uint8_t b)
{
    /* Round-to-nearest 8->5 bit reduction: (c * 31 + 127) / 255 avoids the
     * systematic dark bias of a plain >> 3 shift. */
    return osdg_rgb555(((unsigned)r * 31u + 127u) / 255u,
                       ((unsigned)g * 31u + 127u) / 255u,
                       ((unsigned)b * 31u + 127u) / 255u);
}

uint16_t osdg_mix(uint16_t a, uint16_t b, unsigned t_0_255)
{
    if (t_0_255 > 255u) t_0_255 = 255u;
    unsigned inv = 255u - t_0_255;
    unsigned r = (((a >> 10) & 0x1Fu) * inv + ((b >> 10) & 0x1Fu) * t_0_255 + 127u) / 255u;
    unsigned g = (((a >> 5) & 0x1Fu) * inv + ((b >> 5) & 0x1Fu) * t_0_255 + 127u) / 255u;
    unsigned bl = ((a & 0x1Fu) * inv + (b & 0x1Fu) * t_0_255 + 127u) / 255u;
    return osdg_rgb555(r, g, bl);
}

uint16_t osdg_blend_over(uint16_t dst_argb, uint16_t src_rgb, unsigned alpha_0_255)
{
    if (alpha_0_255 >= 255u) return src_rgb | OSD_ALPHA;
    if (alpha_0_255 == 0u)
        return (dst_argb & OSD_ALPHA) ? dst_argb : s_theme.video_black;
    /* Transparent framebuffer pixels sit over live video. On an unscanned box
     * the video plane is black/blank, so composite against video_black before
     * blending — otherwise translucent panels would change brightness depending
     * on what happened to be left in the buffer. */
    uint16_t base = (dst_argb & OSD_ALPHA) ? dst_argb : s_theme.video_black;
    return osdg_mix(base, src_rgb | OSD_ALPHA, alpha_0_255);
}

void osdg_set_theme(const osdg_theme_t *theme)
{
    s_theme = theme ? *theme : k_default_theme;
}

const osdg_theme_t *osdg_theme(void)
{
    /* Zero-init .bss is not a valid palette if someone draws before init. */
    if (!(s_theme.accent & OSD_ALPHA)) s_theme = k_default_theme;
    return &s_theme;
}

/* --- clipping ------------------------------------------------------------- */

/* Intersect [x,y,w,h] with the screen; returns 0 when nothing remains. */
static int clip_rect(int *x, int *y, int *w, int *h)
{
    if (*w <= 0 || *h <= 0) return 0;
    if (*x < 0) { *w += *x; *x = 0; }
    if (*y < 0) { *h += *y; *y = 0; }
    if (*x >= OSD_W || *y >= OSD_H || *w <= 0 || *h <= 0) return 0;
    if (*x + *w > OSD_W) *w = OSD_W - *x;
    if (*y + *h > OSD_H) *h = OSD_H - *y;
    return (*w > 0 && *h > 0);
}

/* --- primitives ----------------------------------------------------------- */

void osdg_pixel(int x, int y, uint16_t color)
{
    osd_putpixel(x, y, color);
}

/* Bresenham line, all octants, pixel-clipped by osd_putpixel. For extreme
 * off-screen coordinates the iteration count is bounded by first clipping
 * against a generous 2x screen box so a bad caller can never spin forever. */
void osdg_line(int x0, int y0, int x1, int y1, uint16_t color)
{
    x0 = clamp_int(x0, -OSD_W, 2 * OSD_W);
    x1 = clamp_int(x1, -OSD_W, 2 * OSD_W);
    y0 = clamp_int(y0, -OSD_H, 2 * OSD_H);
    y1 = clamp_int(y1, -OSD_H, 2 * OSD_H);

    int dx = (x1 > x0) ? (x1 - x0) : (x0 - x1);
    int sx = (x0 < x1) ? 1 : -1;
    int dy = -((y1 > y0) ? (y1 - y0) : (y0 - y1));
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx + dy;

    for (;;) {
        osd_putpixel(x0, y0, color);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

void osdg_fill(int x, int y, int w, int h, uint16_t color)
{
    osd_fill_rect(x, y, w, h, color);
}

void osdg_fill_blend(int x, int y, int w, int h, uint16_t src_rgb, unsigned alpha_0_255)
{
    if (!clip_rect(&x, &y, &w, &h) || alpha_0_255 == 0u) return;
    volatile uint16_t *fb = (volatile uint16_t *)osd_framebuffer();
    src_rgb |= OSD_ALPHA;
    for (int j = 0; j < h; j++) {
        volatile uint16_t *row = &fb[(y + j) * OSD_W + x];
        for (int i = 0; i < w; i++)
            row[i] = osdg_blend_over(row[i], src_rgb, alpha_0_255);
    }
}

void osdg_border(int x, int y, int w, int h, uint16_t color, int thickness)
{
    if (thickness <= 0 || w <= 0 || h <= 0) return;
    if (thickness * 2 > w) thickness = w / 2;
    if (thickness * 2 > h) thickness = h / 2;
    for (int t = 0; t < thickness; t++)
        osd_frame_rect(x + t, y + t, w - 2 * t, h - 2 * t, color);
}

void osdg_gradient_v(int x, int y, int w, int h, uint16_t top, uint16_t bot)
{
    if (!clip_rect(&x, &y, &w, &h)) return;
    if (h == 1) { osd_hline(x, y, w, osdg_mix(top, bot, 128)); return; }
    for (int j = 0; j < h; j++) {
        unsigned t = (unsigned)j * 255u / (unsigned)(h - 1);
        osd_hline(x, y + j, w, osdg_mix(top, bot, t));
    }
}

void osdg_gradient_h(int x, int y, int w, int h, uint16_t left, uint16_t right)
{
    if (!clip_rect(&x, &y, &w, &h)) return;
    if (w == 1) { osd_fill_rect(x, y, 1, h, osdg_mix(left, right, 128)); return; }
    for (int i = 0; i < w; i++) {
        unsigned t = (unsigned)i * 255u / (unsigned)(w - 1);
        osd_vline(x + i, y, h, osdg_mix(left, right, t));
    }
}

/* Horizontal inset of a rounded corner at row y (0 <= y < r) for radius r.
 * Uses pixel-centre distance so small radii (2..12) look smooth and symmetric. */
static int corner_inset(int r, int y)
{
    if (r <= 1 || y >= r) return 0;
    int cy = 2 * r - 1 - 2 * y;             /* 2 * (r - 0.5 - y) */
    int r2 = 4 * r * r;
    int in = 0;
    while (in < r) {
        int cx = 2 * r - 1 - 2 * in;
        if (cx * cx + cy * cy <= r2 + 2 * r) break;
        in++;
    }
    return in;
}

static int clamp_radius(int w, int h, int r)
{
    if (r < 0) return 0;
    int max_r = (w < h ? w : h) / 2;
    return r > max_r ? max_r : r;
}

void osdg_round_fill(int x, int y, int w, int h, int radius, uint16_t color)
{
    if (w <= 0 || h <= 0) return;
    int r = clamp_radius(w, h, radius);
    for (int j = 0; j < h; j++) {
        int cy = (j < r) ? j : ((j >= h - r) ? (h - 1 - j) : r);
        int in = corner_inset(r, cy);
        osd_hline(x + in, y + j, w - 2 * in, color);
    }
}

void osdg_round_gradient_v(int x, int y, int w, int h, int radius, uint16_t top, uint16_t bot)
{
    if (w <= 0 || h <= 0) return;
    int r = clamp_radius(w, h, radius);
    for (int j = 0; j < h; j++) {
        int cy = (j < r) ? j : ((j >= h - r) ? (h - 1 - j) : r);
        int in = corner_inset(r, cy);
        unsigned t = (h > 1) ? (unsigned)j * 255u / (unsigned)(h - 1) : 0u;
        osd_hline(x + in, y + j, w - 2 * in, osdg_mix(top, bot, t));
    }
}

void osdg_round_border(int x, int y, int w, int h, int radius, uint16_t color)
{
    if (w < 2 || h < 2) return;
    int r = clamp_radius(w, h, radius);
    if (r <= 1) { osd_frame_rect(x, y, w, h, color); return; }

    /* Top and bottom caps between the corner arcs. */
    int cap = corner_inset(r, 0);
    osd_hline(x + cap, y, w - 2 * cap, color);
    osd_hline(x + cap, y + h - 1, w - 2 * cap, color);

    /* Connected stair-steps along all four corner arcs: row j covers the x span
     * between this row's inset and the next row's inset, so no diagonal gaps. */
    for (int j = 0; j < r; j++) {
        int in_cur = corner_inset(r, j);
        int in_nxt = (j + 1 < r) ? corner_inset(r, j + 1) : 0;
        int span = in_cur - in_nxt + 1;
        osd_hline(x + in_nxt, y + j, span, color);
        osd_hline(x + w - 1 - in_cur, y + j, span, color);
        int yb = y + h - 1 - j;
        osd_hline(x + in_nxt, yb, span, color);
        osd_hline(x + w - 1 - in_cur, yb, span, color);
    }
    osd_vline(x, y + r, h - 2 * r, color);
    osd_vline(x + w - 1, y + r, h - 2 * r, color);
}

void osdg_circle(int cx, int cy, int r, uint16_t color)
{
    if (r < 0) return;
    if (r == 0) { osd_putpixel(cx, cy, color); return; }
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        osd_putpixel(cx + x, cy + y, color); osd_putpixel(cx + y, cy + x, color);
        osd_putpixel(cx - y, cy + x, color); osd_putpixel(cx - x, cy + y, color);
        osd_putpixel(cx - x, cy - y, color); osd_putpixel(cx - y, cy - x, color);
        osd_putpixel(cx + y, cy - x, color); osd_putpixel(cx + x, cy - y, color);
        y++;
        if (err < 0) err += 2 * y + 1;
        else { x--; err += 2 * (y - x) + 1; }
    }
}

void osdg_fill_circle(int cx, int cy, int r, uint16_t color)
{
    if (r < 0) return;
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        osd_hline(cx - x, cy + y, 2 * x + 1, color);
        osd_hline(cx - x, cy - y, 2 * x + 1, color);
        if (y != 0 && y != x) {
            osd_hline(cx - y, cy + x, 2 * y + 1, color);
            osd_hline(cx - y, cy - x, 2 * y + 1, color);
        }
        y++;
        if (err < 0) err += 2 * y + 1;
        else { x--; err += 2 * (y - x) + 1; }
    }
}

void osdg_ring(int cx, int cy, int r, int thickness, uint16_t color)
{
    if (thickness <= 0 || r < 0) return;
    for (int t = 0; t < thickness && r - t >= 0; t++) osdg_circle(cx, cy, r - t, color);
}

void osdg_ellipse_arc(int cx, int cy, int rx, int ry, int rot_deg,
                      int start_deg, int sweep_deg, uint16_t color)
{
    if (rx <= 0 || ry <= 0 || sweep_deg == 0) return;
    if (sweep_deg > 360) sweep_deg = 360;
    if (sweep_deg < -360) sweep_deg = -360;
    int step = (sweep_deg > 0) ? 1 : -1;
    int32_t cr = cos_q15(rot_deg), sr = sin_q15(rot_deg);
    int prev_x = 0, prev_y = 0, have_prev = 0;

    /* Step 1 degree; with rx,ry <= 200 the chord between consecutive samples is
     * <= ~3.5 px, and osdg_line bridges it exactly without gaps. */
    for (int a = 0;; a += step) {
        int ang = start_deg + a;
        int32_t ex = (rx * cos_q15(ang)) >> 15;
        int32_t ey = (ry * sin_q15(ang)) >> 15;
        int px = cx + (int)((ex * cr - ey * sr) >> 15);
        int py = cy + (int)((ex * sr + ey * cr) >> 15);
        if (have_prev) osdg_line(prev_x, prev_y, px, py, color);
        else osd_putpixel(px, py, color);
        prev_x = px; prev_y = py; have_prev = 1;
        if (a == sweep_deg) break;
    }
}

/* --- pixel-space text ----------------------------------------------------- */

int osdg_text_width(const char *s, int scale_x)
{
    if (!s) return 0;
    if (scale_x < 1) scale_x = 1;
    if (scale_x > 8) scale_x = 8;
    return (int)strlen(s) * OSD_FONT_W * scale_x;
}

/* Blit an 8x16 glyph at integer horizontal/vertical scale (1..4 typical).
 * Horizontal runs of set bits are coalesced into single fill_rect calls: at
 * scale 3x4 a full "AMS NETWORKS" title is ~150 rectangle fills rather than
 * thousands of single-pixel stores into uncached KSEG1 memory. */
static void glyph_scaled(int px, int py, int sx, int sy, char ch,
                         uint16_t fg, uint16_t bg, int draw_bg)
{
    int cw = OSD_FONT_W * sx, ch_px = OSD_FONT_H * sy;
    if (px >= OSD_W || py >= OSD_H || px + cw <= 0 || py + ch_px <= 0) return;

    unsigned code = (unsigned char)ch;
    if (code < OSD_FONT_FIRST || code > OSD_FONT_LAST) code = '?';
    const uint8_t *glyph = &osd_font_8x16[(code - OSD_FONT_FIRST) * OSD_FONT_H];

    if (draw_bg) osd_fill_rect(px, py, cw, ch_px, bg);

    for (int gy = 0; gy < OSD_FONT_H; gy++) {
        uint8_t bits = glyph[gy];
        if (!bits) continue;
        int ry = py + gy * sy;
        if (ry + sy <= 0 || ry >= OSD_H) continue;
        int gx = 0;
        while (gx < OSD_FONT_W) {
            while (gx < OSD_FONT_W && !(bits & (0x80u >> gx))) gx++;
            if (gx >= OSD_FONT_W) break;
            int start = gx;
            while (gx < OSD_FONT_W && (bits & (0x80u >> gx))) gx++;
            osd_fill_rect(px + start * sx, ry, (gx - start) * sx, sy, fg);
        }
    }
}

void osdg_text_scaled(int x, int y, int sx, int sy, const char *s,
                      uint16_t fg, uint16_t bg, int draw_bg)
{
    if (!s) return;
    sx = clamp_int(sx, 1, 8);
    sy = clamp_int(sy, 1, 8);
    int adv = OSD_FONT_W * sx;
    for (const char *p = s; *p; p++) {
        if (x >= OSD_W) break;
        glyph_scaled(x, y, sx, sy, *p, fg, bg, draw_bg);
        x += adv;
    }
}

void osdg_text(int x, int y, const char *s, uint16_t fg, uint16_t bg, int draw_bg)
{
    osdg_text_scaled(x, y, 1, 1, s, fg, bg, draw_bg);
}

void osdg_text_center(int cx, int y, int sx, int sy, const char *s,
                      uint16_t fg, uint16_t bg, int draw_bg)
{
    if (!s) return;
    osdg_text_scaled(cx - osdg_text_width(s, sx) / 2, y, sx, sy, s, fg, bg, draw_bg);
}

void osdg_text_right(int x_right, int y, const char *s, uint16_t fg, uint16_t bg, int draw_bg)
{
    if (!s) return;
    osdg_text_scaled(x_right - osdg_text_width(s, 1), y, 1, 1, s, fg, bg, draw_bg);
}

/* Draw at 1x1 inside max_w pixels; truncate with ".." if the string is wider so
 * untrusted labels (channel names from SI, SSIDs from beacons) can never spill
 * over adjacent columns or outside a dialog. */
void osdg_text_clipped(int x, int y, int max_w, const char *s,
                       uint16_t fg, uint16_t bg, int draw_bg)
{
    if (!s || max_w < OSD_FONT_W) return;
    int max_chars = max_w / OSD_FONT_W;
    int len = (int)strlen(s);
    if (len <= max_chars) {
        osdg_text(x, y, s, fg, bg, draw_bg);
        return;
    }
    if (max_chars <= 2) {
        for (int i = 0; i < max_chars; i++)
            glyph_scaled(x + i * OSD_FONT_W, y, 1, 1, '.', fg, bg, draw_bg);
        return;
    }
    for (int i = 0; i < max_chars; i++) {
        char c = (i < max_chars - 2) ? s[i] : '.';
        glyph_scaled(x + i * OSD_FONT_W, y, 1, 1, c, fg, bg, draw_bg);
    }
}

void osdg_printf(int x, int y, uint16_t fg, int draw_bg, uint16_t bg, const char *fmt, ...)
{
    char buf[96];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    osdg_text(x, y, buf, fg, bg, draw_bg);
}

/* --- composite widgets ---------------------------------------------------- */

void osdg_backdrop_opaque(void)
{
    const osdg_theme_t *t = osdg_theme();
    osdg_gradient_v(0, 0, OSD_W, OSD_H, t->backdrop_top, t->backdrop_bot);
}

/* Standard dialog/window chrome: soft drop shadow, rounded body, gradient title
 * bar with cyan accent rule, optional right-aligned tag. Returns the inner
 * content rectangle below the title bar. */
osdg_rect_t osdg_window(int x, int y, int w, int h, const char *title, const char *right_tag)
{
    const osdg_theme_t *t = osdg_theme();
    const int title_h = 44;

    /* Translucent shadow so live video (or the TV banner below) still reads. */
    osdg_fill_blend(x + 6, y + 8, w, h, t->shadow, 110);
    osdg_round_fill(x, y, w, h, 8, t->panel_bg);

    /* Title bar with only its top corners rounded: clip per scanline. */
    int r = clamp_radius(w, title_h, 8);
    for (int j = 0; j < title_h; j++) {
        int in = (j < r) ? corner_inset(r, j) : 0;
        uint16_t c = osdg_mix(t->title_top, t->title_bot,
                              (unsigned)j * 255u / (unsigned)(title_h - 1));
        osd_hline(x + in, y + j, w - 2 * in, c);
    }
    osdg_round_border(x, y, w, h, 8, t->border);
    osd_hline(x + 12, y + title_h, w - 24, t->accent);

    if (title) osdg_text_clipped(x + 18, y + 14, w - 130, title, t->text, 0, 0);
    if (right_tag) osdg_text_right(x + w - 16, y + 14, right_tag, t->accent, 0, 0);

    osdg_rect_t body = { (int16_t)(x + 16), (int16_t)(y + title_h + 10),
                         (int16_t)(w - 32), (int16_t)(h - title_h - 18) };
    return body;
}

void osdg_keybar(int x, int y, int w, int h, const osdg_keyhint_t *hints, int count)
{
    const osdg_theme_t *t = osdg_theme();
    osdg_fill(x, y, w, h, t->panel_alt);
    osd_hline(x, y, w, t->border);
    if (!hints || count <= 0) return;

    /* Measure total width first so the legend group is centred. */
    int gap = 16, pill_pad = 10;
    int total = 0;
    int kw[8];
    if (count > 8) count = 8;
    for (int i = 0; i < count; i++) {
        kw[i] = osdg_text_width(hints[i].key ? hints[i].key : "", 1) + 2 * pill_pad;
        total += kw[i] + 6 + osdg_text_width(hints[i].label ? hints[i].label : "", 1);
        if (i) total += gap;
    }
    int cx = x + (w - total) / 2;
    if (cx < x + 4) cx = x + 4;
    int py = y + (h - 20) / 2;
    int ty = y + (h - OSD_FONT_H) / 2;

    for (int i = 0; i < count; i++) {
        uint16_t kc = hints[i].key_color ? hints[i].key_color : t->accent_dim;
        osdg_round_fill(cx, py, kw[i], 20, 4, kc);
        osdg_text(cx + pill_pad, ty, hints[i].key ? hints[i].key : "", t->text, 0, 0);
        cx += kw[i] + 6;
        if (hints[i].label) {
            osdg_text(cx, ty, hints[i].label, t->text_dim, 0, 0);
            cx += osdg_text_width(hints[i].label, 1);
        }
        cx += gap;
    }
}

void osdg_list_row(int x, int y, int w, int h, int selected, int editing,
                   const char *label, const char *value, int has_submenu)
{
    const osdg_theme_t *t = osdg_theme();
    uint16_t fg = t->text;
    uint16_t vfg = t->text_dim;

    if (selected) {
        uint16_t top = editing ? t->edit_top : t->select_top;
        uint16_t bot = editing ? t->edit_bot : t->select_bot;
        osdg_round_gradient_v(x, y, w, h, 5, top, bot);
        osdg_round_border(x, y, w, h, 5, editing ? t->warn : t->accent);
        osdg_fill(x, y + 3, 4, h - 6, t->text);
        vfg = t->text;
    }

    int tx = x + 14;
    int ty = y + (h - OSD_FONT_H) / 2;
    int right_reserve = has_submenu ? 28 : 14;
    int val_w = value ? osdg_text_width(value, 1) + 16 : 0;
    int label_max = w - (tx - x) - val_w - right_reserve;

    if (selected) {
        /* Selection chevron drawn as two crisp strokes, not a font dependency. */
        int cy = y + h / 2;
        osdg_line(x + 7, cy - 4, x + 10, cy, fg);
        osdg_line(x + 10, cy, x + 7, cy + 4, fg);
        tx += 4;
        label_max -= 4;
    }
    if (label) osdg_text_clipped(tx, ty, label_max, label, fg, 0, 0);
    if (value) osdg_text_right(x + w - right_reserve, ty, value, vfg, 0, 0);
    if (has_submenu) {
        int cx = x + w - 16, cy = y + h / 2;
        osdg_line(cx - 3, cy - 5, cx + 2, cy, selected ? fg : t->text_dim);
        osdg_line(cx + 2, cy, cx - 3, cy + 5, selected ? fg : t->text_dim);
    }
}

void osdg_scrollbar(int x, int y, int h, int total, int visible, int top)
{
    const osdg_theme_t *t = osdg_theme();
    if (total <= visible || visible <= 0 || h < 8) return;
    osdg_round_fill(x, y, 5, h, 2, t->track);
    int thumb_h = h * visible / total;
    if (thumb_h < 10) thumb_h = 10;
    int max_top = total - visible;
    int ty = y + (h - thumb_h) * clamp_int(top, 0, max_top) / (max_top ? max_top : 1);
    osdg_round_fill(x, ty, 5, thumb_h, 2, t->accent);
}

void osdg_progress_bar(int x, int y, int w, int h, int pct, uint16_t fill)
{
    const osdg_theme_t *t = osdg_theme();
    pct = clamp_int(pct, 0, 100);
    osdg_round_fill(x, y, w, h, h / 2, t->track);
    int inner_w = w - 4;
    int fill_w = inner_w * pct / 100;
    if (pct > 0 && fill_w < h - 4) fill_w = h - 4;
    if (fill_w > 0) {
        uint16_t hi = osdg_mix(fill, t->text, 70);
        osdg_round_gradient_v(x + 2, y + 2, fill_w, h - 4, (h - 4) / 2, hi, fill);
    }
    osdg_round_border(x, y, w, h, h / 2, t->border);
    if (w >= 64 && h >= 18) {
        char pct_s[8];
        snprintf(pct_s, sizeof pct_s, "%d%%", pct);
        /* Shadowed text stays legible across the fill/track boundary. */
        int tw = osdg_text_width(pct_s, 1);
        int tx = x + (w - tw) / 2, ty = y + (h - OSD_FONT_H) / 2;
        osdg_text(tx + 1, ty + 1, pct_s, t->shadow, 0, 0);
        osdg_text(tx, ty, pct_s, t->text, 0, 0);
    }
}

void osdg_meter(int x, int y, int w, int label_w, const char *label, int pct, int good)
{
    const osdg_theme_t *t = osdg_theme();
    pct = clamp_int(pct, 0, 100);
    uint16_t bar = !good ? t->err : (pct >= 60 ? t->ok : t->warn);
    if (label) osdg_text(x, y + 2, label, t->text_dim, 0, 0);
    int bx = x + label_w;
    int bw = w - label_w - 40;
    if (bw < 16) bw = 16;
    osdg_round_fill(bx, y + 2, bw, 12, 4, t->track);
    int fw = bw * pct / 100;
    if (fw > 0) osdg_round_fill(bx, y + 2, fw < 6 ? 6 : fw, 12, 4, bar);
    osdg_round_border(bx, y + 2, bw, 12, 4, t->border);
    osdg_printf(bx + bw + 6, y, good ? t->text : t->text_dim, 0, 0, "%3d", pct);
}

void osdg_dialog(const char *title, const char *line1, const char *line2,
                 const char *line3, const char *footer, uint16_t accent)
{
    const osdg_theme_t *t = osdg_theme();
    int w = 500, h = 224;
    int x = (OSD_W - w) / 2, y = (OSD_H - h) / 2;
    osdg_rect_t body = osdg_window(x, y, w, h, title, 0);
    osdg_fill(x + 16, y + 44, 4, body.h - 34, accent ? accent : t->accent);

    int ty = body.y + 14;
    int max_w = w - 48;
    if (line1) {
        /* 2x headline when it fits; drop to 1x (clipped with ellipsis) otherwise
         * so long prompts never spill outside the 500 px dialog frame. */
        int sx = (osdg_text_width(line1, 2) <= max_w) ? 2 : 1;
        if (osdg_text_width(line1, sx) <= max_w) {
            osdg_text_center(OSD_W / 2, ty, sx, 1, line1, t->text, 0, 0);
        } else {
            osdg_text_clipped(x + 24, ty, max_w, line1, t->text, 0, 0);
        }
        ty += 26;
    }
    if (line2) {
        if (osdg_text_width(line2, 1) <= max_w) osdg_text_center(OSD_W / 2, ty, 1, 1, line2, t->text, 0, 0);
        else osdg_text_clipped(x + 24, ty, max_w, line2, t->text, 0, 0);
        ty += 24;
    }
    if (line3) {
        if (osdg_text_width(line3, 1) <= max_w) osdg_text_center(OSD_W / 2, ty, 1, 1, line3, t->text_dim, 0, 0);
        else osdg_text_clipped(x + 24, ty, max_w, line3, t->text_dim, 0, 0);
    }
    if (footer) {
        if (osdg_text_width(footer, 1) <= max_w) osdg_text_center(OSD_W / 2, y + h - 30, 1, 1, footer, t->accent, 0, 0);
        else osdg_text_clipped(x + 24, y + h - 30, max_w, footer, t->accent, 0, 0);
    }
}

/* --- full screens --------------------------------------------------------- */

/* Stage 1: AMS NETWORKS boot splash.
 * Opaque 720x576 frame: deep-space gradient, satellite + tilted orbit emblem,
 * 3x-scaled brand title, initialisation stage text and a live progress bar. */
void osdg_boot_splash(int pct, const char *stage_text)
{
    const osdg_theme_t *t = osdg_theme();
    pct = clamp_int(pct, 0, 100);
    osdg_backdrop_opaque();

    /* Subtle horizon glow bands behind the emblem (pure integer gradients). */
    osdg_fill_blend(0, 120, OSD_W, 180, t->title_bot, 45);

    /* Emblem centred at (360, 168): globe + two orbital rings + satellite. */
    const int cx = OSD_W / 2, cy = 166;
    osdg_fill_circle(cx, cy, 46, t->title_bot);
    osdg_ring(cx, cy, 46, 2, t->accent);
    /* Latitude/longitude hints on the globe. */
    osdg_ellipse_arc(cx, cy, 20, 46, 0, 0, 360, t->accent_dim);
    osdg_ellipse_arc(cx, cy, 46, 14, 0, 0, 360, t->accent_dim);
    osd_hline(cx - 44, cy, 88, t->accent_dim);

    /* Inclined geostationary orbit and a small satellite body on the arc. */
    osdg_ellipse_arc(cx, cy, 104, 34, -22, 0, 360, t->accent);
    {
        int ang = -58;
        int32_t ex = (104 * cos_q15(ang)) >> 15;
        int32_t ey = (34 * sin_q15(ang)) >> 15;
        int32_t cr = cos_q15(-22), sr = sin_q15(-22);
        int sx = cx + (int)((ex * cr - ey * sr) >> 15);
        int sy = cy + (int)((ex * sr + ey * cr) >> 15);
        osdg_fill(sx - 14, sy - 3, 8, 6, t->warn);    /* solar panel L */
        osdg_fill(sx + 6, sy - 3, 8, 6, t->warn);     /* solar panel R */
        osdg_fill(sx - 4, sy - 5, 8, 10, t->text);    /* bus           */
    }

    /* Brand name: 12 chars * 8 px * scale 4 = 384 px wide, 64 px tall. */
    osdg_text_center(cx + 2, 248 + 2, 4, 4, "AMS NETWORKS", t->shadow, 0, 0);
    osdg_text_center(cx, 248, 4, 4, "AMS NETWORKS", t->text, 0, 0);
    osdg_text_center(cx, 322, 2, 1, "DIGITAL SATELLITE RECEIVER", t->accent, 0, 0);
    osdg_text_center(cx, 346, 1, 1, "DVB-S / DVB-S2  |  MIPS32  |  PAL 720x576",
                     t->text_dim, 0, 0);

    /* Loading region. */
    osdg_text_center(cx, 408, 2, 1, "Booting...", t->text, 0, 0);
    osdg_progress_bar(cx - 190, 442, 380, 24, pct, t->accent);
    if (stage_text)
        osdg_text_center(cx, 476, 1, 1, stage_text, t->text_dim, 0, 0);

    osd_hline(OSDG_SAFE_X, 528, OSDG_SAFE_W, t->border);
    osdg_text(OSDG_SAFE_X + 4, 540, "ALi M3510C platform", t->text_dim, 0, 0);
    osdg_text_right(OSD_W - OSDG_SAFE_X - 4, 540, "Please wait", t->text_dim, 0, 0);
}

/* Stage 2: Live TV with an empty channel database. Video plane stays
 * transparent everywhere except the clean notification card and hint bar. */
void osdg_no_program_screen(const char *detail, int show_menu_hint)
{
    const osdg_theme_t *t = osdg_theme();
    osd_clear(COLOR_TRANSPARENT);

    /* Small top-left status pill so the user knows the box is alive on TV. */
    osdg_fill_blend(28, 24, 236, 30, t->panel_bg, 215);
    osdg_round_border(28, 24, 236, 30, 5, t->border);
    osdg_fill_circle(44, 39, 5, t->err);
    osdg_text(56, 31, "AMS NETWORKS  |  CH --", t->text, 0, 0);

    /* Centred notification card. */
    int w = 540, h = 196;
    int x = (OSD_W - w) / 2, y = 170;
    osdg_fill_blend(x + 5, y + 7, w, h, t->shadow, 120);
    osdg_round_fill(x, y, w, h, 8, t->panel_bg);
    osdg_round_border(x, y, w, h, 8, t->border);
    osdg_fill(x, y, w, 4, t->warn);

    /* Warning triangle icon drawn from primitives. */
    int ix = x + 56, iy = y + 84;
    osdg_line(ix, iy - 24, ix - 24, iy + 18, t->warn);
    osdg_line(ix - 24, iy + 18, ix + 24, iy + 18, t->warn);
    osdg_line(ix + 24, iy + 18, ix, iy - 24, t->warn);
    osdg_line(ix, iy - 23, ix - 23, iy + 17, t->warn);
    osdg_line(ix + 23, iy + 17, ix, iy - 23, t->warn);
    osdg_fill(ix - 1, iy - 8, 3, 14, t->warn);
    osdg_fill(ix - 1, iy + 10, 3, 3, t->warn);

    osdg_text(x + 104, y + 48, "No Signal / No Program Found", t->text, 0, 0);
    osdg_text_clipped(x + 104, y + 80, w - 128,
                      (detail && detail[0]) ? detail : "The channel database is empty.",
                      t->text_dim, 0, 0);
    osd_hline(x + 24, y + 124, w - 48, t->border);
    if (show_menu_hint) {
        const char *hint = "Open Main Menu -> Installation -> Satellite Search";
        int pill_w = 60, gap = 10;
        int group_w = pill_w + gap + osdg_text_width(hint, 1);
        int gx = x + (w - group_w) / 2;
        if (gx < x + 20) gx = x + 20;
        osdg_round_fill(gx, y + 142, pill_w, 22, 4, t->accent_dim);
        osdg_text(gx + 10, y + 145, "MENU", t->text, 0, 0);
        osdg_text_clipped(gx + pill_w + gap, y + 145, (x + w - 20) - (gx + pill_w + gap),
                          hint, t->accent, 0, 0);
    } else {
        osdg_text_clipped(x + 104, y + 145, w - 128, "Check LNB cable or press MENU to rescan.",
                          t->text_dim, 0, 0);
    }
}

/* TV information banner (bottom third, classic STB placement). */
void osdg_tv_banner(const char *header, const char *line1, const char *line2,
                    uint16_t header_color)
{
    const osdg_theme_t *t = osdg_theme();
    osd_clear(COLOR_TRANSPARENT);
    int x = 32, y = 416, w = OSD_W - 64, h = 128;
    osdg_fill_blend(x, y, w, h, t->panel_bg, 235);
    osdg_round_border(x, y, w, h, 6, t->border);
    osdg_fill(x, y, 6, h, header_color ? header_color : t->accent);
    if (header) osdg_text_clipped(x + 20, y + 14, w - 40, header,
                                  header_color ? header_color : t->accent, 0, 0);
    if (line1)  osdg_text_clipped(x + 20, y + 46, w - 40, line1, t->text, 0, 0);
    if (line2)  osdg_text_clipped(x + 20, y + 76, w - 40, line2, t->text_dim, 0, 0);
    osdg_text_right(x + w - 16, y + 102, "AMS NETWORKS", t->text_dim, 0, 0);
}

void osdg_volume_osd(unsigned volume, int muted)
{
    const osdg_theme_t *t = osdg_theme();
    if (volume > 100u) volume = 100u;
    int x = 48, y = 44, w = 280, h = 56;
    osdg_fill_blend(x, y, w, h, t->panel_bg, 235);
    osdg_round_border(x, y, w, h, 6, t->border);
    osdg_text(x + 14, y + 20, muted ? "MUTE" : "VOL", muted ? t->err : t->text, 0, 0);
    osdg_progress_bar(x + 64, y + 16, 158, 24, muted ? 0 : (int)volume,
                      muted ? t->err : t->ok);
    osdg_printf(x + 232, y + 20, t->text, 0, 0, "%3u", volume);
}

/* --- on-screen keyboard --------------------------------------------------- */

/* 4 rows x 13 columns = 52 printable cells, US-layout style. Together with
 * Shift this covers ALL 95 printable ASCII characters 0x20..0x7E (verified by
 * tests/host_test_osd.c), so any WPA2 passphrase or channel name is typable. */
/* US-QWERTY base layers (rows 0-1 exact; rows 2-3 have 13 columns vs a PC's 12
 * and 11, so the extra columns repeat '.', '@', '-', '_' and Space for fast WPA
 * passphrase and RTSP URL entry. 104 cells cover all 95 printable ASCII chars.) */
static const char k_kb_plain[OSDG_KB_ROWS][OSDG_KB_COLS] = {
    { '1','2','3','4','5','6','7','8','9','0','-','=','`' },
    { 'q','w','e','r','t','y','u','i','o','p','[',']','\\' },
    { 'a','s','d','f','g','h','j','k','l',';','\'','.',' ' },
    { 'z','x','c','v','b','n','m',',','.','/','-','_',' ' },
};

static const char k_kb_shifted[OSDG_KB_ROWS][OSDG_KB_COLS] = {
    { '!','@','#','$','%','^','&','*','(',')','_','+','~' },
    { 'Q','W','E','R','T','Y','U','I','O','P','{','}','|' },
    { 'A','S','D','F','G','H','J','K','L',':','"','@',' ' },
    { 'Z','X','C','V','B','N','M','<','>','?','-','_',' ' },
};

char osdg_kb_char(int cell, int shift)
{
    if (cell < 0 || cell >= OSDG_KB_CELLS) return '\0';
    return shift ? k_kb_shifted[cell / OSDG_KB_COLS][cell % OSDG_KB_COLS]
                 : k_kb_plain[cell / OSDG_KB_COLS][cell % OSDG_KB_COLS];
}

void osdg_keyboard(int x, int y, const char *title, const char *text, int masked,
                   int focus_cell, int shift, int max_len)
{
    const osdg_theme_t *t = osdg_theme();
    if (!text) text = "";

    osdg_text(x, y, title ? title : "Text input", t->text_dim, 0, 0);
    /* Input field showing the tail of the string so long WPA keys stay visible. */
    int field_w = 480;
    int max_vis = (field_w - 24) / OSD_FONT_W;
    size_t len = strlen(text);
    char shown[64];
    size_t start = (len > (size_t)max_vis) ? len - (size_t)max_vis : 0;
    size_t n = len - start;
    if (n > sizeof shown - 1) n = sizeof shown - 1;
    for (size_t i = 0; i < n; i++) shown[i] = masked ? '*' : text[start + i];
    shown[n] = '\0';

    osdg_round_fill(x, y + 22, field_w, 28, 4, t->track);
    osdg_round_border(x, y + 22, field_w, 28, 4, t->accent_dim);
    osdg_text(x + 10, y + 28, shown, t->text, 0, 0);
    int cur_x = x + 10 + (int)n * OSD_FONT_W;
    if (cur_x < x + field_w - 12) osdg_fill(cur_x, y + 27, 8, 16, t->accent);
    osdg_printf(x + field_w + 8, y + 28, t->text_dim, 0, 0, "%u/%d",
                (unsigned)len, max_len);

    /* Character grid. */
    int gx0 = x, gy0 = y + 64, cw = 36, ch = 30;
    for (int cell = 0; cell < OSDG_KB_CELLS; cell++) {
        int col = cell % OSDG_KB_COLS;
        int row = cell / OSDG_KB_COLS;
        int cx = gx0 + col * cw, cy = gy0 + row * ch;
        int sel = (focus_cell == cell);
        uint16_t bg = sel ? t->select_bot : t->panel_alt;
        osdg_round_fill(cx + 1, cy + 1, cw - 3, ch - 3, 4, bg);
        osdg_round_border(cx + 1, cy + 1, cw - 3, ch - 3, 4, sel ? t->accent : t->border);
        char s[2] = { osdg_kb_char(cell, shift), '\0' };
        if (s[0] == ' ') s[0] = '_';
        osdg_text_center(cx + cw / 2, cy + 7, 1, 1, s, sel ? t->text : t->text, 0, 0);
    }

    /* Action buttons on the fifth row. */
    static const char *const k_act[OSDG_KB_ACTIONS] = { "Backspace", "Clear", "ABC/abc", "OK" };
    static const int k_act_w[OSDG_KB_ACTIONS] = { 128, 100, 120, 96 };
    int ay = gy0 + OSDG_KB_ROWS * ch + 6;
    int ax = gx0 + 4;
    for (int i = 0; i < OSDG_KB_ACTIONS; i++) {
        int cell = OSDG_KB_CELLS + i;
        int sel = (focus_cell == cell);
        uint16_t bg = sel ? t->select_bot : t->panel_alt;
        if (i == OSDG_KB_SHIFT - OSDG_KB_CELLS && shift && !sel) bg = t->accent_dim;
        if (i == OSDG_KB_OK - OSDG_KB_CELLS && !sel) bg = t->title_top;
        osdg_round_fill(ax, ay, k_act_w[i], 28, 4, bg);
        osdg_round_border(ax, ay, k_act_w[i], 28, 4, sel ? t->accent : t->border);
        osdg_text_center(ax + k_act_w[i] / 2, ay + 6, 1, 1, k_act[i], t->text, 0, 0);
        ax += k_act_w[i] + 12;
    }
}
