/* EndGameDDF at the ending: completion, the custom screen, and the keys that close it. */
#ifndef JPT_ENDGAME_HOST_H
#define JPT_ENDGAME_HOST_H

#include <stdint.h>

#include "recomp_types.h"

#ifdef __cplusplus
extern "C" {
#endif

void endgame_configure(void);
/* Whether fm.ini named a custom ending screen this session can show. */
int endgame_enabled(void);
/* CVideoWnd::Play sees this name: 1 for the win movie and credits, whose completion it notes. */
int endgame_begin_play(const char* name);
/* After CVideoWnd::Play returns: the custom screen, once, after the credits. */
void endgame_end_play(uint32_t video, const char* name);
/* SignalGameCompleted or the game's own CEndGameAction: the campaign is won. */
int endgame_signal_completed(void);
/* A key message the game is about to handle: 1 when it closed the custom screen. */
int endgame_key(unsigned message, unsigned vk);
/* The CQuitWnd::UIButtonUp entry, before its own switch: every button closes the custom screen. */
void endgame_button_hook(void);

#ifdef __cplusplus
}
#endif

#endif
