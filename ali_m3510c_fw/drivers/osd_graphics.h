/* osd_graphics.h — pixel-space 2D graphics primitives and OSD widget toolkit.
 *
 * Layering:
 *   hal_osd.[ch]        raw uncached ARGB1555 framebuffer + 8x16 cell text
 *   osd_graphics.[ch]   clipped pixel/line/gradient/rounded-rect/circle/ellipse,
 *                       integer-scaled text, alpha compositing, themed widgets
 *   menu_engine.[ch]    hierarchical UI state machine (screens, focus, actions)
 *   main.c              boot flow, driver init, host callbacks, event loop
 *
 * Rules for this layer:
 *   - freestanding C99, integer-only (no FPU on the 24KEc build), no heap;
 *   - every primitive clips to the 720x576 framebuffer, including negative
 *     origins and oversized widths/heights;
 *   - coordinates are always in PIXELS (unlike the 8x16 cell API in hal_osd.h).
 */
#ifndef OSD_GRAPHICS_H
#define OSD_GRAPHICS_H

#include <stdint.h>
#include "drivers/hal_osd.h"

/* PAL title-safe margins (~5% overscan guard on 720x576 CRT/HDMI scalers). */
#define OSDG_SAFE_X         40
#define OSDG_SAFE_Y         28
#define OSDG_SAFE_W         (OSD_W - 2 * OSDG_SAFE_X)
#define OSDG_SAFE_H         (OSD_H - 2 * OSDG_SAFE_Y)

/* Compile-time 8-bit RGB -> opaque ARGB1555 (round-to-nearest 8->5 bits). */
#define OSDG_RGB8(r, g, b) \
    ((uint16_t)(OSD_ALPHA | (((((unsigned)(r) * 31u) + 127u) / 255u) << 10) | \
                (((((unsigned)(g) * 31u) + 127u) / 255u) << 5)  | \
                ((((unsigned)(b) * 31u) + 127u) / 255u)))

typedef struct {
    int16_t x, y;
    int16_t w, h;
} osdg_rect_t;

/* Themed palette. All colours carry bit15 = 1 (opaque). */
typedef struct {
    uint16_t backdrop_top;      /* opaque splash background gradient       */
    uint16_t backdrop_bot;
    uint16_t video_black;       /* assumed luma behind transparent OSD     */
    uint16_t panel_bg;
    uint16_t panel_alt;
    uint16_t title_top;
    uint16_t title_bot;
    uint16_t accent;
    uint16_t accent_dim;
    uint16_t select_top;
    uint16_t select_bot;
    uint16_t edit_top;
    uint16_t edit_bot;
    uint16_t border;
    uint16_t text;
    uint16_t text_dim;
    uint16_t text_dark;
    uint16_t ok;
    uint16_t warn;
    uint16_t err;
    uint16_t track;             /* empty progress / meter track            */
    uint16_t shadow;
} osdg_theme_t;

/* Remote-key legend entry for the bottom key bar. */
typedef struct {
    const char *key;            /* e.g. "UP/DN", "OK", "EXIT"              */
    const char *label;          /* e.g. "Move", "Select", "Back"           */
    uint16_t    key_color;      /* pill colour (0 = theme accent_dim)      */
} osdg_keyhint_t;

/* On-screen keyboard geometry shared by renderer and menu_engine navigation. */
#define OSDG_KB_COLS        13
#define OSDG_KB_ROWS        4
#define OSDG_KB_CELLS       (OSDG_KB_COLS * OSDG_KB_ROWS)   /* 52 cells          */
#define OSDG_KB_BACKSPACE   52
#define OSDG_KB_CLEAR       53
#define OSDG_KB_SHIFT       54
#define OSDG_KB_OK          55
#define OSDG_KB_ACTIONS     4
#define OSDG_KB_TOTAL       (OSDG_KB_CELLS + OSDG_KB_ACTIONS)
char osdg_kb_char(int cell, int shift); /* printable char for 0..51, '\0' else */

/* --- colour helpers (pure integer functions) ----------------------------- */
uint16_t osdg_rgb(uint8_t r, uint8_t g, uint8_t b);       /* opaque ARGB1555     */
uint16_t osdg_rgb555(unsigned r5, unsigned g5, unsigned b5);
uint16_t osdg_mix(uint16_t a, uint16_t b, unsigned t_0_255);
uint16_t osdg_blend_over(uint16_t dst_argb, uint16_t src_rgb, unsigned alpha_0_255);
void     osdg_set_theme(const osdg_theme_t *theme);      /* NULL = default      */
const osdg_theme_t *osdg_theme(void);

/* --- clipped drawing primitives ------------------------------------------ */
void osdg_pixel(int x, int y, uint16_t color);
void osdg_line(int x0, int y0, int x1, int y1, uint16_t color);
void osdg_fill(int x, int y, int w, int h, uint16_t color);
void osdg_fill_blend(int x, int y, int w, int h, uint16_t src_rgb, unsigned alpha_0_255);
void osdg_border(int x, int y, int w, int h, uint16_t color, int thickness);
void osdg_gradient_v(int x, int y, int w, int h, uint16_t top, uint16_t bot);
void osdg_gradient_h(int x, int y, int w, int h, uint16_t left, uint16_t right);
void osdg_round_fill(int x, int y, int w, int h, int radius, uint16_t color);
void osdg_round_border(int x, int y, int w, int h, int radius, uint16_t color);
void osdg_round_gradient_v(int x, int y, int w, int h, int radius, uint16_t top, uint16_t bot);
void osdg_circle(int cx, int cy, int r, uint16_t color);
void osdg_fill_circle(int cx, int cy, int r, uint16_t color);
void osdg_ring(int cx, int cy, int r, int thickness, uint16_t color);
/* Rotated ellipse arc: degrees clockwise from +X; rx, ry semi-axes in pixels;
 * rot_deg rotates the ellipse in screen space. Integer Q15 trig, no FPU. */
void osdg_ellipse_arc(int cx, int cy, int rx, int ry, int rot_deg,
                      int start_deg, int sweep_deg, uint16_t color);

/* --- pixel-space text (8x16 base font, integer scaling 1..4) -------------- */
int  osdg_text_width(const char *s, int scale_x);
void osdg_text(int x, int y, const char *s, uint16_t fg, uint16_t bg, int draw_bg);
void osdg_text_scaled(int x, int y, int sx, int sy, const char *s,
                      uint16_t fg, uint16_t bg, int draw_bg);
void osdg_text_center(int cx, int y, int sx, int sy, const char *s,
                      uint16_t fg, uint16_t bg, int draw_bg);
void osdg_text_right(int x_right, int y, const char *s, uint16_t fg, uint16_t bg, int draw_bg);
void osdg_text_clipped(int x, int y, int max_w, const char *s,
                       uint16_t fg, uint16_t bg, int draw_bg);
void osdg_printf(int x, int y, uint16_t fg, int draw_bg, uint16_t bg, const char *fmt, ...)
     __attribute__((format(printf, 6, 7)));

/* --- themed composite widgets -------------------------------------------- */
void     osdg_backdrop_opaque(void);       /* full-screen opaque gradient   */
osdg_rect_t osdg_window(int x, int y, int w, int h, const char *title, const char *right_tag);
void     osdg_keybar(int x, int y, int w, int h, const osdg_keyhint_t *hints, int count);
void     osdg_list_row(int x, int y, int w, int h, int selected, int editing,
                       const char *label, const char *value, int has_submenu);
void     osdg_scrollbar(int x, int y, int h, int total, int visible, int top);
void     osdg_progress_bar(int x, int y, int w, int h, int pct, uint16_t fill);
void     osdg_meter(int x, int y, int w, int label_w, const char *label, int pct, int good);
void     osdg_dialog(const char *title, const char *line1, const char *line2,
                     const char *line3, const char *footer, uint16_t accent);

/* Full screens owned by the graphics layer. All end without committing so the
 * caller can batch a final osd_commit() (except where noted in .c). */
void osdg_boot_splash(int pct, const char *stage_text);
void osdg_no_program_screen(const char *detail, int show_menu_hint);
void osdg_tv_banner(const char *header, const char *line1, const char *line2,
                    uint16_t header_color);
void osdg_volume_osd(unsigned volume, int muted);
void osdg_keyboard(int x, int y, const char *title, const char *text, int masked,
                   int focus_cell, int shift, int max_len);

#endif /* OSD_GRAPHICS_H */
