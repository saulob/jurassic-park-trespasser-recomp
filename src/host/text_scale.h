#ifndef TRESPASSER_TEXT_SCALE_H
#define TRESPASSER_TEXT_SCALE_H

/* The game's own debug text (the cheat console, LOC's Location and Facing) is laid out for 480 lines. On a screen taller than 600
 * lines it grows with the screen so that it stays readable; up to 600 it is the game's. */
static inline int text_scale_px(int base, int screen_h) {
    if (screen_h <= 600 || base <= 0) return base;
    return (int)(((long long)base * screen_h + 200) / 400);
}

/* The console's font is 20 % larger than that scale. */
static inline int console_scale_px(int base, int screen_h) { return screen_h <= 600 ? base : text_scale_px(base, screen_h) * 6 / 5; }

/* A small margin from the screen's edges. */
static inline int edge_margin_px(int screen_h) { return screen_h <= 600 ? 0 : screen_h / 120; }

/* LOC prints Location and Facing at (0, 15) and (0, 30): the line height of the game's system font, 16 px at 480 lines. On a tall
 * screen the text is 42 px at 1440 lines, the first line sits in the margin and the second one line pitch below it. */
static inline int loc_font_px(int screen_h) { return screen_h <= 600 ? 0 : (screen_h * 7 + 120) / 240; }

static inline void loc_text_origin(int x, int y, int screen_h, int* out_x, int* out_y) {
    const int px = loc_font_px(screen_h), pitch = px * 11 / 10, margin = edge_margin_px(screen_h);
    if (!px) {
        *out_x = x;
        *out_y = y;
        return;
    }
    *out_x = margin + x;
    *out_y = margin + (y > 15 ? (y - 15) * pitch / 15 : 0);
}

#endif
