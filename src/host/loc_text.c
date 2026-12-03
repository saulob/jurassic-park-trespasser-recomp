#include "loc_text.h"

#include "text_scale.h"

static HFONT s_font;
static int s_font_px, s_font_charset = -1;

static HFONT loc_font(int px, int charset) {
    HFONT font;
    if (s_font && s_font_px == px && s_font_charset == charset) return s_font;
    font = CreateFontA(-px, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, charset, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       NONANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, "Arial");
    if (!font) return NULL;
    if (s_font) DeleteObject(s_font);
    s_font = font;
    s_font_px = px;
    s_font_charset = charset;
    return font;
}

void loc_text_release(void) {
    if (s_font) DeleteObject(s_font);
    s_font = NULL;
    s_font_px = 0;
    s_font_charset = -1;
}

BOOL loc_text_draw(HDC dc, int x, int y, const char* text, int count, int screen_h) {
    const int px = loc_font_px(screen_h), shadow = 1 + px / 24;
    int ox, oy, charset = DEFAULT_CHARSET;
    LOGFONTA lf;
    HGDIOBJ current = GetCurrentObject(dc, OBJ_FONT);
    HFONT font = NULL;
    HGDIOBJ previous = NULL;
    COLORREF color;
    int mode;
    UINT align;
    BOOL ok;
    if (current && GetObjectA(current, sizeof lf, &lf) == sizeof lf) charset = lf.lfCharSet;
    if (px) font = loc_font(px, charset);
    loc_text_origin(x, y, screen_h, &ox, &oy);
    color = SetTextColor(dc, RGB(0, 0, 0));
    mode = SetBkMode(dc, TRANSPARENT);
    align = SetTextAlign(dc, TA_LEFT | TA_TOP);
    if (font) previous = SelectObject(dc, font);
    ok = TextOutA(dc, ox + shadow, oy + shadow, text, count);
    SetTextColor(dc, RGB(255, 255, 255));
    ok = TextOutA(dc, ox, oy, text, count) && ok;
    if (previous) SelectObject(dc, previous);
    SetTextAlign(dc, align);
    SetBkMode(dc, mode);
    SetTextColor(dc, color);
    return ok;
}
