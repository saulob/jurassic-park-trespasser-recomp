/* EndGameDDF: the fm.ini name, the menu file it names, and the DDF it must be. */
#ifndef JPT_ENDGAME_H
#define JPT_ENDGAME_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define JPT_ENDGAME_NAME_MAX 60
#define JPT_ENDGAME_PATH_MAX 260

typedef enum {
    JPT_ENDGAME_NOT_SET, /* no value: the original game's ending */
    JPT_ENDGAME_SET,     /* a usable name */
    JPT_ENDGAME_INVALID  /* empty, a path, or a name the game cannot open */
} jpt_endgame_declared_t;

typedef enum {
    JPT_ENDGAME_DDF_OK,
    JPT_ENDGAME_DDF_EMPTY,
    JPT_ENDGAME_DDF_BINARY,
    JPT_ENDGAME_DDF_TOO_LARGE,
    JPT_ENDGAME_DDF_NO_BACKGROUND,
    JPT_ENDGAME_DDF_MALFORMED
} jpt_endgame_ddf_t;

/* The value of fm.ini's EndGameDDF. "end" -> "end", "menu\end.ddf" -> invalid, "" -> not set. */
jpt_endgame_declared_t jpt_endgame_name(const char* value, char name[JPT_ENDGAME_NAME_MAX]);
/* "menu/<name>.ddf", the file CUIWnd reads below the data folder. */
int jpt_endgame_path(const char* name, char path[JPT_ENDGAME_PATH_MAX]);
/* Whether this DDF is one the game's window reader can take: text, a BACKGROUND with its four numbers, and a whole token table. */
jpt_endgame_ddf_t jpt_endgame_ddf_check(const void* data, size_t size, char* why, size_t cap);
/* "no EndGameDDF", "a menu file nowhere", ... for diagnostics. */
const char* jpt_endgame_ddf_name(jpt_endgame_ddf_t result);

#ifdef __cplusplus
}
#endif

#endif
