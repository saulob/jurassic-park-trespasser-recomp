/*
 * The game's console (Ctrl+F11) looks a command up in its own table and switches on it. The cases retail compiled out (INVUL,
 * 1.0's TELE) and the ones a missing or overlong argument crashes (1.0's GORE, IMOUSE and SORT, 1.1's TELE and SORT) jump to
 * host entries of guest code; each entry ends inside the original parser at the case or the switch's common exit (its alias
 * entries), so the parser's frame, epilogue and return value stay the game's. 1.1's switch stops before DINOS, which its Enter
 * handler (CGameWnd's vtable slot 13) runs for that one command.
 */
#include "console_cheats.h"

#include <stdio.h>
#include <string.h>

#include "cheats.h"
#include "debug_menu.h"
#include "guest_abi.h"
#include "host_code.h"
#include "level_actions.h"

#define GAMEWND_VTABLE GVA(0x00645C3C)
#define GAMEWND_KEY_SLOT 0x34u
#define GAMEWND_CONSOLE 0x38u
#define EDIT_GET_TEXT 0x6Cu
#define RENDERER GVA(0x006D2224)
#define SORT_METHOD 0x48u
#define KEY_RETURN 0x0Du
#define SCRATCH 0x100u
#define TEXT_MAX 256
#define NAME_MAX 16
#define LOG_LIMIT 40

static struct {
    cc_parser_t p;
    uint32_t original[CC_COMMANDS];
    uint32_t gore_default, handler;
    recomp_func_t parser_fn, handler_fn;
    uint32_t entry[CC_COMMANDS], key_entry;
    int ready, logs;
} S;

#define NOTE(...)                                                                                                       \
    do {                                                                                                                \
        if (S.logs < LOG_LIMIT && ++S.logs) host_log("console", __VA_ARGS__);                                           \
    } while (0)

static const char* command(int id, char* out) {
    uint32_t name = 0;
    if (!guest_read32(S.p.names + 8u * (uint32_t)id, &name) || !guest_read_string(name, out, NAME_MAX)) snprintf(out, NAME_MAX, "#%d", id);
    return out;
}

static uint32_t argument(void) { return S.p.arg == CC_ARG_EBP ? g_ebp : g_esi; }

static int read_text(uint32_t va, char* out) { return va && guest_read_string(va, out, TEXT_MAX) && strlen(out) < TEXT_MAX - 1u; }

/* The rest of the original parser from label: the case, or the common exit that returns "recognised". */
static void resume(uint32_t label) {
    g_alias_entry = label;
    S.parser_fn();
}

static void refuse(int id, const char* why) {
    char name[NAME_MAX];
    NOTE("%s ignored: %s", command(id, name), why);
    resume(S.p.exit);
}

/* F10's free camera and the other host cheats give the game its own state before the player moves (F10's Teleport rule). */
static void host_cheats_out(void) {
    guest_regs_t r;
    guest_regs_save(&r);
    cheats_suspend();
    guest_regs_restore(&r);
}

static void invul(void) {
    char name[NAME_MAX];
    if (cheats_console_invulnerable() < 0) NOTE("%s: there is no player", command(CC_INVUL, name));
    resume(S.p.exit);
}

static void tele(void) {
    char text[TEXT_MAX], name[NAME_MAX];
    float at[3];
    guest_regs_t r;
    int moved;
    if (!read_text(argument(), text) || !cc_tele_position(text, at)) {
        refuse(CC_TELE, "it takes x, y, z");
        return;
    }
    if (S.original[CC_TELE] != S.p.exit) {
        host_cheats_out();
        resume(S.original[CC_TELE]);
        return;
    }
    guest_regs_save(&r);
    g_esp -= SCRATCH;
    moved = debug_menu_teleport(at, g_esp);
    g_esp += SCRATCH;
    guest_regs_restore(&r);
    if (!moved) NOTE("%s %.2f, %.2f, %.2f: there is nothing to move", command(CC_TELE, name), at[0], at[1], at[2]);
    resume(S.p.exit);
}

static void tnext(void) {
    host_cheats_out();
    resume(S.original[CC_TNEXT]);
}

/* 1.0 hands sscanf a NULL text; 1.1 stores Gore 2 without one, and 1.0 does the same here. */
static void gore(void) { resume(argument() ? S.original[CC_GORE] : S.gore_default); }

static void imouse(void) {
    if (!argument()) refuse(CC_IMOUSE, "it takes 0, 1 or 2");
    else resume(S.original[CC_IMOUSE]);
}

static void sort(void) {
    char text[TEXT_MAX];
    uint32_t renderer = 0, settings = 0;
    if (!read_text(argument(), text) || !cc_sort_word_fits(text)) refuse(CC_SORT, "it takes BTF or FTB");
    else if (!guest_read32(RENDERER, &renderer) || !renderer || !guest_read32(renderer, &settings) || !settings ||
             !guest_writable(settings + SORT_METHOD, 4))
        refuse(CC_SORT, "there are no render settings");
    else resume(S.original[CC_SORT]);
}

static void bionicwoman(void) {
    char name[NAME_MAX];
    const float factor = cc_bionic_toggle(level_actions_bionic());
    level_actions_set_bionic(factor);
    NOTE("%s: game speed x%.2f", command(CC_BIONICWOMAN, name), factor);
    resume(S.p.exit);
}

/* 1.1's Enter: DINOS, the command its switch no longer reaches, flips the AI system's bBoring as 1.0's case does. */
static void console_key(void) {
    char text[TEXT_MAX], name[NAME_MAX];
    uint32_t line = 0, control = 0, system, flags;
    guest_regs_t r;
    if (g_alias_entry || MEM32(g_esp + 8u) != KEY_RETURN) {
        S.handler_fn();
        return;
    }
    guest_regs_save(&r);
    if (guest_read32(g_ecx + GAMEWND_CONSOLE, &control) && control && guest_call_virtual(control, EDIT_GET_TEXT, NULL, 0, &line) &&
        read_text(line, text) && cc_command_is(text, command(CC_DINOS, name)) && cheats_read_ai(&system, &flags)) {
        const int frozen = !((flags >> CHEATS_AI_BORING_SHIFT) & 0xFFu);
        if (cheats_freeze_ai(frozen)) NOTE("%s: the animals are %s", name, frozen ? "frozen" : "free");
    }
    guest_regs_restore(&r);
    S.handler_fn();
}

static int read_code(uint32_t va, uint8_t* out, size_t n) {
    if (!va || !guest_readable(va, (uint32_t)n)) return 0;
    memcpy(out, (const void*)ADDR(va), n);
    return 1;
}

/* An image that already holds the host's entries (installed twice without a reload) keeps the originals read before. */
static int layout(void) {
    uint8_t code[CC_PARSER_BYTES];
    uint32_t parser, value;
    memset(&S.p, 0, sizeof S.p);
    if (!GAMEWND_VTABLE || !guest_read32(GAMEWND_VTABLE + GAMEWND_KEY_SLOT, &value)) return 0;
    if (value != S.key_entry) S.handler = value;
    if (!read_code(S.handler, code, CC_HANDLER_BYTES) || !(parser = cc_handler_parser(code, CC_HANDLER_BYTES, S.handler)) ||
        !read_code(parser, code, CC_PARSER_BYTES) || !cc_decode_parser(code, CC_PARSER_BYTES, parser, &S.p) ||
        !(S.parser_fn = recomp_resolve(parser)))
        return 0;
    for (int i = 0; i <= S.p.last_case; i++) {
        if (!guest_read32(S.p.jumps + 4u * (uint32_t)i, &value)) return 0;
        if (!S.entry[i] || value != S.entry[i]) S.original[i] = value;
    }
    S.gore_default = 0;
    if (!S.p.null_checked && read_code(S.original[CC_GORE], code, 0x24)) S.gore_default = cc_gore_default(code, 0x24, S.original[CC_GORE]);
    return S.original[CC_INVUL] == S.p.exit && (S.p.null_checked || S.gore_default);
}

static void register_entries(void) {
    static const recomp_func_t k_entries[CC_COMMANDS] = {
        [CC_INVUL] = invul, [CC_TELE] = tele, [CC_TNEXT] = tnext, [CC_GORE] = gore, [CC_IMOUSE] = imouse, [CC_SORT] = sort, [CC_BIONICWOMAN] = bionicwoman,
    };
    if (S.ready) return;
    for (int i = 0; i < CC_COMMANDS; i++)
        if (k_entries[i] && !(S.entry[i] = guest_host_code_register(k_entries[i]))) return;
    if (!(S.key_entry = guest_host_code_register(console_key))) return;
    S.ready = 1;
}

/* The slots this release needs: 1.1 tests GORE's and IMOUSE's text itself and has its own TELE. */
static int wanted(int id) {
    if (id == CC_GORE || id == CC_IMOUSE) return !S.p.null_checked;
    return id == CC_INVUL || id == CC_TELE || id == CC_TNEXT || id == CC_SORT || id == CC_BIONICWOMAN;
}

void console_cheats_install(void) {
    int restored = 0;
    S.logs = 0;
    register_entries();
    if (!S.ready || !layout()) {
        memset(&S.p, 0, sizeof S.p);
        host_log("console", "the game's console parser is not the expected code: its commands stay as the release has them");
        return;
    }
    for (int i = 0; i <= S.p.last_case; i++) {
        if (!wanted(i)) continue;
        if (!guest_write_image32(S.p.jumps + 4u * (uint32_t)i, S.entry[i])) {
            host_log("console", "switch slot %d could not be pointed at the host", i);
            continue;
        }
        restored++;
    }
    if (S.p.last_case < CC_DINOS) {
        S.handler_fn = recomp_resolve(S.handler);
        if (S.handler_fn && guest_write_image32(GAMEWND_VTABLE + GAMEWND_KEY_SLOT, S.key_entry)) restored++;
        else host_log("console", "the console's Enter handler could not be wrapped: DINOS stays as this release has it");
    }
    host_log("console", "ExecuteCheat 0x%08X (switch to %d, %s): %d host entries", S.p.parser, S.p.last_case,
             S.p.null_checked ? "1.1" : "1.0", restored);
}

int console_cheats_layout(cc_parser_t* out) {
    if (!S.p.parser) return 0;
    *out = S.p;
    return 1;
}
