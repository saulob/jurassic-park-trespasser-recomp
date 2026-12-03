/* The console box, LOC's text metrics and the console's backing, as pure functions; included by the Windows and Linux suites that link
 * debug_menu_policy.c (CHECK is theirs). */
#ifndef JPT_CONSOLE_PRESENTATION_CHECKS_H
#define JPT_CONSOLE_PRESENTATION_CHECKS_H

#include <stddef.h>

#include "debug_menu_policy.h"
#include "text_scale.h"

static void test_console_bar(void) {
    const dm_bar_t retail = dm_console_bar(0, 300, 20, 14, 640, 480), tall = dm_console_bar(0, 300, 20, 14, 800, 600);
    const dm_bar_t qhd = dm_console_bar(0, 300, 20, 14, 2560, 1440), uhd = dm_console_bar(0, 300, 20, 14, 3840, 2160);
    const dm_bar_t narrow = dm_console_bar(0, 300, 20, 14, 1000, 1200);
    int x, y;
    CHECK(retail.left == 0 && retail.top == 460 && retail.right == 300 && retail.bottom == 480 && retail.font == 14,
          "at 480 lines the console box is the game's own: 300x20 along the bottom left, 14 px (%d,%d-%d,%d, %d)", retail.left, retail.top,
          retail.right, retail.bottom, retail.font);
    CHECK(tall.top == 580 && tall.bottom == 600 && tall.right == 300 && tall.font == 14, "and up to 600 lines it is unchanged");
    CHECK(qhd.left == 12 && qhd.bottom == 1428 && qhd.top == 1342 && qhd.right == 1956 && qhd.font == 60,
          "at 1440 lines the font is 20 %% above the 50 px text scale, the box keeps a 12 px margin and holds longer commands (%d,%d-%d,%d, %d px)",
          qhd.left, qhd.top, qhd.right, qhd.bottom, qhd.font);
    CHECK(uhd.left == 18 && uhd.bottom == 2142 && uhd.top == 2013 && uhd.right == 2934 && uhd.font == 91, "and at 2160 lines (%d,%d-%d,%d, %d px)",
          uhd.left, uhd.top, uhd.right, uhd.bottom, uhd.font);
    CHECK(narrow.right == 990, "the box never runs past the screen's right margin (%d)", narrow.right);
    CHECK(qhd.bottom - qhd.top >= qhd.font + 20, "the box is taller than its text");
    CHECK(text_scale_px(16, 480) == 16 && text_scale_px(16, 600) == 16 && text_scale_px(16, 1440) == 58 && text_scale_px(0, 1440) == 0,
          "the game text scale is retail up to 600 lines");
    CHECK(console_scale_px(14, 600) == 14 && console_scale_px(14, 1440) == 60 && edge_margin_px(480) == 0 && edge_margin_px(1440) == 12,
          "the console scale and margins");
    CHECK(loc_font_px(480) == 0 && loc_font_px(600) == 0 && loc_font_px(720) == 21 && loc_font_px(1080) == 32 && loc_font_px(1440) == 42 &&
              loc_font_px(2160) == 63,
          "LOC's font is 42 px at 1440 lines and retail up to 600");
    loc_text_origin(0, 15, 1440, &x, &y);
    CHECK(x == 12 && y == 12, "Location sits in the upper-left margin (%d,%d)", x, y);
    loc_text_origin(0, 30, 1440, &x, &y);
    CHECK(x == 12 && y == 58, "Facing is one compact line pitch below it (%d,%d)", x, y);
    loc_text_origin(0, 30, 480, &x, &y);
    CHECK(x == 0 && y == 30, "up to 600 lines the retail positions stay");
}

static void test_console_backing(void) {
    enum { BW = 9, BH = 6, KEY = 0x07E0, TEXT = 0xFFFF };
    unsigned short px[BH * BW];
    int dark = 0, keyed = 0, changed;
    for (int i = 0; i < BH * BW; i++) px[i] = KEY;
    px[2 * BW + 3] = TEXT;
    px[3 * BW + 4] = TEXT;
    changed = dm_console_backing(px, BW, BW, BH);
    CHECK(changed == 27, "half of the keyed background is darkened, not the text (%d)", changed);
    for (int y = 0; y < BH; y++)
        for (int x = 0; x < BW; x++) {
            const unsigned short v = px[y * BW + x];
            dark += v == 0;
            keyed += v == KEY;
            if (v == TEXT) CHECK((x == 3 && y == 2) || (x == 4 && y == 3), "only the two text pixels keep their colour");
        }
    CHECK(dark == 27 && keyed == 25 && px[BH * BW - 1] == KEY, "a checkerboard: the scene shows through the rest, the key pixel stays (%d dark, %d keyed)",
          dark, keyed);
    CHECK(dm_console_backing(px, BW, BW, BH) == 0, "the backing is applied once");
    CHECK(dm_console_backing(NULL, BW, BW, BH) == 0 && dm_console_backing(px, 2, BW, BH) == 0 && dm_console_backing(px, BW, 1, 1) == 0,
          "invalid rasters are left alone");
}

#endif
