#ifndef TRESPASSER_LOC_TEXT_H
#define TRESPASSER_LOC_TEXT_H

#include <windows.h>

/* LOC's Location and Facing lines: white text over a dark shadow on a transparent background, whatever state the DC was in. The
 * DC's text colour, background mode, alignment and font are restored. (x, y) is the retail position. */
BOOL loc_text_draw(HDC dc, int x, int y, const char* text, int count, int screen_h);
void loc_text_release(void);

#endif
