#include "console_cheats_policy.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static uint32_t read32(const uint8_t* p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

/* Hex bytes, "??" for any byte; spaces are ignored. */
static int match(const uint8_t* code, size_t n, size_t at, const char* pattern) {
    for (const char* p = pattern; *p;) {
        unsigned v;
        if (*p == ' ') {
            p++;
            continue;
        }
        if (at >= n) return 0;
        if (p[0] != '?' && (sscanf(p, "%2x", &v) != 1 || code[at] != v)) return 0;
        at++;
        p += 2;
    }
    return 1;
}

#define HANDLER "8B 44 24 08 81 EC 00 01 00 00 83 F8 0D 53 8B D9 74"
#define HANDLER_CALL 0x7Bu
#define PARSER "8B 44 24 04 83 EC ?? 53 55 56 57 6A 20 50 FF 15 ?? ?? ?? ??"
#define PARSER_10 "8B E8 83 C4 08 85 ED 74 05 C6 45 00 00 45 A1 ?? ?? ?? ?? 33 F6 85 C0 7E ?? 8B 1D ?? ?? ?? ?? BF"
#define PARSER_11 "8B F0 83 C4 08 85 F6 74 04 C6 06 00 46 A1 ?? ?? ?? ?? 33 FF 85 C0 7E ?? 8B 2D ?? ?? ?? ?? BB"
#define GORE_10 "8D 44 24 48 50 68 ?? ?? ?? ?? 55 FF 15 ?? ?? ?? ?? 8B 44 24 54 83 C4 0C 83 F8 02 7E 07 B8 02 00 00 00"
#define GORE_STORE_2 0x1Du

uint32_t cc_handler_parser(const uint8_t* code, size_t n, uint32_t va) {
    if (!code || !match(code, n, 0, HANDLER) || !match(code, n, HANDLER_CALL, "8D 4C 24 0C 51 E8 ?? ?? ?? ??")) return 0;
    return va + HANDLER_CALL + 10u + read32(code + HANDLER_CALL + 6u);
}

/* cmp index, last; [mov ebx, 1;] ja exit; jmp [index*4 + jumps] */
static int decode_switch(const uint8_t* code, size_t n, uint32_t va, cc_parser_t* out) {
    for (size_t at = 0x40; at + 24 <= n; at++) {
        size_t ja;
        if (code[at] != 0x83 || (code[at + 1] != 0xFE && code[at + 1] != 0xFF)) continue;
        ja = at + 3 + (match(code, n, at + 3, "BB 01 00 00 00") ? 5u : 0u);
        if (!match(code, n, ja, "0F 87 ?? ?? ?? ?? FF 24") || code[ja + 8] != (code[at + 1] == 0xFE ? 0xB5 : 0xBD)) continue;
        out->last_case = code[at + 2];
        out->exit = va + (uint32_t)ja + 6u + read32(code + ja + 2);
        out->jumps = read32(code + ja + 9);
        return out->last_case >= CC_BIONICWOMAN && out->last_case < CC_COMMANDS;
    }
    return 0;
}

int cc_decode_parser(const uint8_t* code, size_t n, uint32_t va, cc_parser_t* out) {
    memset(out, 0, sizeof *out);
    if (!code || !match(code, n, 0, PARSER)) return 0;
    if (match(code, n, 0x14, PARSER_10)) {
        out->arg = CC_ARG_EBP;
        out->count = read32(code + 0x23);
        out->names = read32(code + 0x34);
    } else if (match(code, n, 0x14, PARSER_11)) {
        out->arg = CC_ARG_ESI;
        out->null_checked = 1;
        out->count = read32(code + 0x22);
        out->names = read32(code + 0x33);
    } else {
        return 0;
    }
    out->parser = va;
    return decode_switch(code, n, va, out);
}

uint32_t cc_gore_default(const uint8_t* gore_case, size_t n, uint32_t va) {
    return gore_case && match(gore_case, n, 0, GORE_10) ? va + GORE_STORE_2 : 0;
}

int cc_tele_position(const char* text, float out[3]) {
    return text && sscanf(text, "%f, %f, %f", &out[0], &out[1], &out[2]) == 3 && isfinite(out[0]) && isfinite(out[1]) && isfinite(out[2]);
}

int cc_sort_word_fits(const char* text) {
    size_t n = 0;
    if (!text) return 0;
    while (isspace((unsigned char)*text)) text++;
    while (text[n] && !isspace((unsigned char)text[n])) n++;
    return n > 0 && n < CC_SORT_WORD;
}

float cc_bionic_toggle(float factor) { return factor == 1.0f ? CC_BIONIC_SLOW : 1.0f; }

int cc_command_is(const char* line, const char* name) {
    if (!line || !name) return 0;
    for (; *line && *line != ' '; line++, name++)
        if (!*name || tolower((unsigned char)*line) != tolower((unsigned char)*name)) return 0;
    return *name == 0;
}
