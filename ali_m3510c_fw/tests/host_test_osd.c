/* Host unit tests for hal_osd, osd_graphics (widgets/keyboard/clipping) and
 * driver_ch455 (segment table, diff-write suppression, 0xB8070004 mailbox). */
#include <stdint.h>
#include "drivers/hal_osd.h"
#include "drivers/osd_graphics.h"
#include "drivers/driver_ch455.h"
#include "drivers/hal_ali3510c.h"
#include "os/libc_min.h"

static int s_fail;
#define CHECK(cond) do { \
    if (!(cond)) { hal_printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); s_fail++; } \
} while (0)

static uint16_t *guard_fb(void) { return osd_framebuffer(); }

static int opaque_count(void)
{
    const uint16_t *fb = osd_framebuffer();
    int n = 0;
    for (int i = 0; i < OSD_W * OSD_H; i++) if (fb[i] & 0x8000u) n++;
    return n;
}

static void test_color_and_pixels(void)
{
    CHECK(osd_init() == 0);
    CHECK(osd_is_ready());

    /* OSDG_RGB8 forces bit 15 (opaque) and truncates 8 -> 5 bits per channel. */
    CHECK(OSDG_RGB8(255, 255, 255) == 0xFFFFu);
    CHECK(OSDG_RGB8(0, 0, 0) == 0x8000u);
    CHECK(OSDG_RGB8(255, 0, 0) == 0xFC00u);
    CHECK(OSDG_RGB8(0, 255, 0) == 0x83E0u);
    CHECK(OSDG_RGB8(0, 0, 255) == 0x801Fu);

    osd_clear(COLOR_TRANSPARENT);
    CHECK(opaque_count() == 0);

    /* Negative and out-of-range coordinates must clip, never wrap or corrupt. */
    osd_putpixel(-1, 0, COLOR_WHITE);
    osd_putpixel(0, -1, COLOR_WHITE);
    osd_putpixel(OSD_W, 0, COLOR_WHITE);
    osd_putpixel(0, OSD_H, COLOR_WHITE);
    CHECK(opaque_count() == 0);

    osd_putpixel(0, 0, COLOR_RED);
    osd_putpixel(OSD_W - 1, OSD_H - 1, COLOR_GREEN);
    CHECK(osd_getpixel(0, 0) == COLOR_RED);
    CHECK(osd_getpixel(OSD_W - 1, OSD_H - 1) == COLOR_GREEN);
    CHECK(osd_getpixel(-1, 5) == COLOR_TRANSPARENT);
    CHECK(osd_getpixel(OSD_W, 5) == COLOR_TRANSPARENT);
    CHECK(opaque_count() == 2);

    /* Partially off-screen rects still paint only the visible intersection. */
    osd_clear(COLOR_TRANSPARENT);
    osdg_fill(-10, -10, 20, 20, COLOR_WHITE);       /* visible 10x10 = 100 */
    CHECK(opaque_count() == 100);
    osdg_fill(OSD_W - 5, OSD_H - 5, 50, 50, COLOR_BLUE);  /* +25 */
    CHECK(opaque_count() == 125);
    osdg_border(-5, -5, 15, 15, COLOR_RED, 2);
    CHECK(opaque_count() >= 125);                   /* must not crash or corrupt */

    /* Zero / negative sizes are no-ops. */
    int before = opaque_count();
    osdg_fill(10, 10, 0, 10, COLOR_WHITE);
    osdg_fill(10, 10, 10, -4, COLOR_WHITE);
    osdg_line(10, 10, 10, 10, 0);
    CHECK(opaque_count() == before);
}

static void test_text_and_widgets(void)
{
    uint16_t *fb = guard_fb();
    osd_clear(COLOR_TRANSPARENT);
    CHECK(osdg_text_width("", 1) == 0);
    CHECK(osdg_text_width("ABC", 1) == 24);
    CHECK(osdg_text_width("ABC", 3) == 72);
    CHECK(osdg_text_width(0, 1) == 0);

    /* Out-of-range glyph (<32 or >126) renders '?' rather than reading past font. */
    osd_clear(COLOR_TRANSPARENT);
    osdg_text(10, 10, "\x01\x7F", COLOR_WHITE, 0, 0);
    int c1 = opaque_count();
    osd_clear(COLOR_TRANSPARENT);
    osdg_text(10, 10, "??", COLOR_WHITE, 0, 0);
    int c2 = opaque_count();
    CHECK(c1 == c2 && c2 > 0);

    /* Clipped text never exceeds the given pixel width. */
    char probe[8];
    (void)probe;
    osdg_text_clipped(50, 50, 40, "ABCDEFGHIJKLMNOP", COLOR_WHITE, 0, 0);
    for (int y = 50; y < 66; y++)
        for (int x = 90; x < 200; x++)
            CHECK(fb[y * OSD_W + x] == COLOR_TRANSPARENT);

    /* Full screens must stay inside the framebuffer and set opaque pixels. */
    osdg_boot_splash(50, "Initializing tuner...");
    CHECK(opaque_count() == OSD_W * OSD_H);
    osdg_no_program_screen("The channel database is empty.", 1);
    int np = opaque_count();
    CHECK(np > 20000 && np < OSD_W * OSD_H);
    /* Verify the No-Program card hint stays strictly inside the card border:
     * card spans x=90..629, so x=635..700 on the hint row must be untouched. */
    for (int x = 636; x < 700; x++)
        CHECK(fb[(170 + 148) * OSD_W + x] == COLOR_TRANSPARENT);

    osdg_tv_banner("0001  PTV News", "Paksat 1R 38E | 3727 H 27500", "LOCKED", COLOR_GREEN);
    CHECK(opaque_count() > 10000);
    osdg_volume_osd(65, 0);
    CHECK(opaque_count() > 500);
    osdg_dialog("Confirm", "A fairly long confirmation message that would overflow at 2x scale!",
                "Second line", 0, "OK / EXIT", COLOR_YELLOW);
    /* Dialog spans x=110..609: verify nothing leaked outside at line1 height. */
    int dy = (OSD_H - 224) / 2 + 58;
    for (int x = 0; x < 105; x++)
        for (int y = dy; y < dy + 16; y++)
            CHECK(fb[y * OSD_W + x] == COLOR_TRANSPARENT);
}

static void test_keyboard_ascii(void)
{
    /* All 95 printable ASCII characters (32..126) must appear at least once
     * across the 52 plain + 52 shifted key cells (104 slots -> 9 intentional
     * repeats). Digits must be unshifted on row 0, letters lower/upper, and
     * Space present in both layers so Shift never locks out spaces. */
    int seen[128];
    memset(seen, 0, sizeof seen);
    for (int cell = 0; cell < OSDG_KB_CELLS; cell++) {
        for (int sh = 0; sh <= 1; sh++) {
            unsigned char c = (unsigned char)osdg_kb_char(cell, sh);
            CHECK(c >= 32 && c <= 126);
            if (c < 128) seen[c]++;
        }
    }
    for (int c = 32; c <= 126; c++) {
        if (seen[c] < 1) hal_printf("  missing ASCII %d ('%c')\n", c, c);
        CHECK(seen[c] >= 1);
    }
    for (int d = 0; d < 10; d++)
        CHECK(osdg_kb_char(d == 0 ? 9 : d - 1, 0) == (char)('0' + d));
    for (int i = 0; i < 26; i++) {
        int found_lo = 0, found_hi = 0;
        for (int cell = 13; cell < OSDG_KB_CELLS; cell++) {
            if (osdg_kb_char(cell, 0) == 'a' + i) found_lo = 1;
            if (osdg_kb_char(cell, 1) == 'A' + i) found_hi = 1;
        }
        CHECK(found_lo && found_hi);
    }
    CHECK(osdg_kb_char(-1, 0) == '\0');
    CHECK(osdg_kb_char(OSDG_KB_CELLS, 0) == '\0');
    CHECK(osdg_kb_char(OSDG_KB_BACKSPACE, 0) == '\0');

    osd_clear(COLOR_TRANSPARENT);
    osdg_keyboard(100, 80, "WPA2", "SecretPass1!", 1, OSDG_KB_OK, 0, 32);
    CHECK(opaque_count() > 5000);
    osdg_keyboard(100, 80, "Rename", "PTV News", 0, 12, 1, 16);
    CHECK(opaque_count() > 5000);
}

static void test_ch455(void)
{
    CHECK(ch455_char_to_segments('0') == 0x3F);
    CHECK(ch455_char_to_segments('8') == 0x7F);
    CHECK(ch455_char_to_segments('-') == 0x40);
    CHECK(ch455_char_to_segments(' ') == 0x00);
    CHECK(ch455_char_to_segments('E') == 0x79);
    CHECK(ch455_char_to_segments('N') == 0x36);
    CHECK(ch455_char_to_segments('n') == 0x54);
    CHECK(ch455_char_to_segments('U') == 0x3E);

    CHECK(ch455_init() == 0);
    uint32_t w0 = ch455_bus_writes();
    CHECK(w0 >= 5);                         /* sys enable + 4 blank digits */

    /* BOOT -> 7-seg lowercase b + O O + t so it never looks like "8007". */
    CHECK(ch455_char_to_segments('B') == 0x7C);
    CHECK(ch455_char_to_segments('T') == 0x78);
    ch455_show_text("BOOT");
    CHECK(strcmp(ch455_last_text(), "BOOT") == 0);
    /* Last physical write must be DIG0 (rightmost 't' = 0x78) at 0xB8070004. */
    uint32_t last = REG32(CH455_MMIO_DATA);
    CHECK((last >> 8) == CH455_CMD_DIG0);
    CHECK((last & 0xFFu) == 0x78u);

    /* Diff-write: repeating the same string must not write any digit again. */
    uint32_t w_boot = ch455_bus_writes();
    ch455_show_text("BOOT");
    CHECK(ch455_bus_writes() == w_boot);

    /* Single-digit change writes exactly one digit frame. */
    ch455_show_text("BOAT");
    CHECK(ch455_bus_writes() == w_boot + 1);
    last = REG32(CH455_MMIO_DATA);
    CHECK((last >> 8) == CH455_CMD_DIG1);   /* 3rd column from left = DIG1 */
    CHECK((last & 0xFFu) == ch455_char_to_segments('A'));

    /* Spec strings and channel formatting. */
    ch455_show_text("----");
    CHECK(strcmp(ch455_last_text(), "----") == 0);
    ch455_show_channel(1);
    CHECK(strcmp(ch455_last_text(), "   1") == 0);
    ch455_show_channel(42);
    CHECK(strcmp(ch455_last_text(), "  42") == 0);
    ch455_show_channel(0);
    CHECK(strcmp(ch455_last_text(), "----") == 0);
    ch455_show_channel(10000);
    CHECK(strcmp(ch455_last_text(), "----") == 0);

    ch455_show_text("MENU");
    CHECK(strlen(ch455_last_text()) == 4);
    ch455_show_text("SCAN");
    ch455_show_text("UPG ");

    CHECK(ch455_set_brightness(0) == -1);
    CHECK(ch455_set_brightness(9) == -1);
    CHECK(ch455_set_brightness(4) == 0);
    CHECK(((REG32(CH455_MMIO_DATA) >> 4) & 7u) == 4u);
    CHECK(ch455_set_brightness(8) == 0);
    uint32_t sys = REG32(CH455_MMIO_DATA);
    CHECK((sys >> 8) == CH455_CMD_SYS);
    CHECK((sys & 1u) == 1u);                /* ENA */
    CHECK(((sys >> 4) & 7u) == 0u);         /* intensity 000 = 8/8 (max) */
    ch455_sleep(1);
    CHECK((REG32(CH455_MMIO_DATA) & CH455_SYS_SLEEP) != 0u);
    ch455_sleep(0);
    CHECK((REG32(CH455_MMIO_DATA) & CH455_SYS_SLEEP) == 0u);
}

int main(void)
{
    test_color_and_pixels();
    test_text_and_widgets();
    test_keyboard_ascii();
    test_ch455();
    hal_printf("%s: %d failure(s)\n", s_fail ? "FAIL" : "PASS", s_fail);
    return s_fail ? 1 : 0;
}
