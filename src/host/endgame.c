#include "endgame.h"

#include <string.h>

#include "guest_abi.h"
#include "guest_features.h"
#include "jpt_custom_level.h"
#include "jpt_endgame.h"
#include "jpt_level_scripts.h"

#define QUIT_WND_CTOR GVA(0x00416190)
#define WORLD GVA(0x0073F444)
#define START_UI_WND_OFFSET (18u * 4u)
#define END_SCREEN_BYTES 0x200u
#define END_BACKGROUND 8u
#define END_EXIT 0xCu

static struct {
    char name[JPT_ENDGAME_NAME_MAX];
    int enabled;
    int completed, shown;
    uint32_t screen;
} E;

static int call_keep(uint32_t va, uint32_t self, const uint32_t* args, int count, uint32_t* result) {
    const uint32_t eax = g_eax, ebx = g_ebx, esi = g_esi, edi = g_edi, ebp = g_ebp;
    const uint32_t fk = g_flag_k, fa = g_flag_a, fb = g_flag_b, fcf = g_flag_cf;
    const int ok = guest_call(va, self, args, count, 0, result);
    g_eax = eax, g_ebx = ebx, g_esi = esi, g_edi = edi, g_ebp = ebp;
    g_flag_k = fk, g_flag_a = fa, g_flag_b = fb, g_flag_cf = fcf;
    return ok;
}

static int same_name(const char* a, const char* b) {
    while (*a && *b) {
        char x = *a++, y = *b++;
        if (x == '\\') x = '/';
        if (y == '\\') y = '/';
        if (x >= 'A' && x <= 'Z') x = (char)(x - 'A' + 'a');
        if (y >= 'A' && y <= 'Z') y = (char)(y - 'A' + 'a');
        if (x != y) return 0;
    }
    return *a == 0 && *b == 0;
}

void endgame_configure(void) {
    const char* declared = jpt_custom_level_end_game_name();
    char name[JPT_ENDGAME_NAME_MAX];
    memset(&E, 0, sizeof E);
    if (jpt_endgame_name(declared, name) != JPT_ENDGAME_SET) return;
    memcpy(E.name, name, sizeof E.name);
    E.enabled = 1;
}

int endgame_enabled(void) { return E.enabled; }

static int game_completed(void) {
    guest_ui_view_t view;
    if (!guest_ui_probe(&view)) return 0;
    return view.kind != GUEST_WND_MAIN_MENU && view.kind != GUEST_WND_VIDEO && view.kind != GUEST_WND_LOADER;
}

int endgame_begin_play(const char* name) {
    const int win = same_name(name, "menu/win") || same_name(name, "menu/win.smk");
    const int credits = same_name(name, "menu/credits") || same_name(name, "menu/credits.smk");
    if (!win && !credits) return 0;
    if (!E.completed && (win || game_completed())) {
        E.completed = 1;
        jpt_level_scripts_completed();
        host_log("endgame", "the campaign is complete: OnGameCompleted and OnLevelEnd(false), %s", name);
    }
    return 1;
}

static void close_screen(void) {
    if (!E.screen) return;
    MEM8(E.screen + END_BACKGROUND) = 1;
    MEM32(E.screen + END_EXIT) = 0;
}

void endgame_end_play(uint32_t video, const char* name) {
    uint32_t manager, screen, start, result = 0;
    if (!E.enabled || !E.completed || E.shown || !video || !name ||
        (!same_name(name, "menu/credits") && !same_name(name, "menu/credits.smk")) ||
        !guest_read32(video + 4u, &manager) || !manager)
        return;
    E.shown = 1;
    if (!jpt_custom_level_active()) {
        host_log("endgame", "EndGameDDF=%s: no custom level is active, the original ending stays", E.name);
        return;
    }
    if (!jpt_custom_level_begin_ending(E.name)) {
        host_log("endgame", "EndGameDDF=%s: the name cannot be a menu file, the original ending stays", E.name);
        return;
    }
    screen = guest_persist(END_SCREEN_BYTES);
    if (!screen || !call_keep(QUIT_WND_CTOR, screen, &manager, 1, &result) || !guest_read32(screen, &result) ||
        !result) {
        jpt_custom_level_end_ending();
        host_log("endgame", "EndGameDDF=%s: the game's window could not be made, the original ending stays", E.name);
        return;
    }
    start = 0;
    if (!guest_read32(result + START_UI_WND_OFFSET, &start) || !start) {
        jpt_custom_level_end_ending();
        host_log("endgame", "EndGameDDF=%s: the game's window has no StartUIWnd", E.name);
        return;
    }
    host_log("endgame", "showing menu/%s.ddf after the credits", E.name);
    E.screen = screen;
    call_keep(start, screen, NULL, 0, &result);
    E.screen = 0;
    jpt_custom_level_end_ending();
}

int endgame_signal_completed(void) {
    uint32_t world = 0;
    if (!guest_read32(WORLD, &world) || !world || !guest_writable(world + 0x50u, 1u)) return 0;
    MEM8(world + 0x50) = 1;
    if (!E.completed) {
        E.completed = 1;
        jpt_level_scripts_signal_completed();
    }
    host_log("endgame", "SignalGameCompleted: the campaign is complete");
    return 1;
}

int endgame_key(unsigned message, unsigned vk) {
    const int down = message == 0x0100u || message == 0x0104u;
    if (!E.screen || !down || (vk != 0x1Bu && vk != 0x20u && vk != 0x0Du)) return 0;
    close_screen();
    return 1;
}

void endgame_button_hook(void) {
    if (E.screen && g_ecx == E.screen) close_screen();
}

void GHOOK(0x00416210)(void) { endgame_button_hook(); }


