/* The game's console commands whose cases retail compiled out or left unsafe, restored inside its own parser (both hosts). */
#ifndef JPT_CONSOLE_CHEATS_H
#define JPT_CONSOLE_CHEATS_H

#include "console_cheats_policy.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Points the parser's switch at the host's entries; logs what it restored and why anything was left as retail has it. */
void console_cheats_install(void);
/* What the install found: 0 before it ran or when the code was not the expected one. */
int console_cheats_layout(cc_parser_t* out);

#ifdef __cplusplus
}
#endif

#endif
