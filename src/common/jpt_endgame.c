#include "jpt_endgame.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

static int same(const char* a, const char* b) {
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
        a++, b++;
    }
    return *a == 0 && *b == 0;
}

static int name_char(char c) { return isalnum((unsigned char)c) || c == '_' || c == '-' || c == ' '; }

jpt_endgame_declared_t jpt_endgame_name(const char* value, char name[JPT_ENDGAME_NAME_MAX]) {
    size_t n = 0;
    name[0] = 0;
    if (!value) return JPT_ENDGAME_NOT_SET;
    while (*value == ' ' || *value == '\t' || *value == '=') value++;
    if (*value == '"') value++;
    while (value[n] && value[n] != '\r' && value[n] != '\n' && value[n] != '"') n++;
    while (n && (value[n - 1] == ' ' || value[n - 1] == '\t')) n--;
    if (!n) return JPT_ENDGAME_NOT_SET;
    if (n >= JPT_ENDGAME_NAME_MAX || n > 48) return JPT_ENDGAME_INVALID;
    for (size_t i = 0; i < n; i++) {
        if (!name_char(value[i])) return JPT_ENDGAME_INVALID;
        name[i] = value[i];
    }
    name[n] = 0;
    while (n && name[n - 1] == ' ') name[--n] = 0;
    return n ? JPT_ENDGAME_SET : JPT_ENDGAME_NOT_SET;
}

int jpt_endgame_path(const char* name, char path[JPT_ENDGAME_PATH_MAX]) {
    int n = snprintf(path, JPT_ENDGAME_PATH_MAX, "menu/%s.ddf", name ? name : "");
    return n > 0 && n < JPT_ENDGAME_PATH_MAX;
}

jpt_endgame_ddf_t jpt_endgame_ddf_check(const void* data, size_t size, char* why, size_t cap) {
    const unsigned char* p = (const unsigned char*)data;
    int background = 0;
    if (why && cap) why[0] = 0;
    if (!p || !size) return JPT_ENDGAME_DDF_EMPTY;
    if (size > (1u << 20)) return JPT_ENDGAME_DDF_TOO_LARGE;
    for (size_t i = 0; i < size; i++) {
        const unsigned char c = p[i];
        if (!c) return JPT_ENDGAME_DDF_BINARY;
        if (c < 0x20 && c != '\r' && c != '\n' && c != '\t') return JPT_ENDGAME_DDF_BINARY;
    }
    /* Every line of the reader's table starts with BACKGROUND or UICTRL; a BACKGROUND carries its four numbers. */
    for (size_t i = 0; i < size;) {
        size_t begin = i, end;
        char line[512];
        char keyword[32];
        int numbers[4];
        while (i < size && p[i] != '\n') i++;
        end = i;
        if (i < size) i++;
        while (begin < end && isspace(p[begin])) begin++;
        while (end > begin && isspace(p[end - 1])) end--;
        if (begin == end || p[begin] == ';') continue;
        if (end - begin >= sizeof line) end = begin + sizeof line - 1;
        memcpy(line, p + begin, end - begin);
        line[end - begin] = 0;
        if (sscanf(line, "%31s", keyword) != 1) continue;
        if (same(keyword, "BACKGROUND")) {
            if (sscanf(line, "%*s %d %d %d %d", &numbers[0], &numbers[1], &numbers[2], &numbers[3]) != 4) {
                if (why && cap) snprintf(why, cap, "BACKGROUND without its four numbers");
                return JPT_ENDGAME_DDF_MALFORMED;
            }
            if (numbers[2] <= 0 || numbers[3] <= 0) {
                if (why && cap) snprintf(why, cap, "BACKGROUND of %dx%d", numbers[2], numbers[3]);
                return JPT_ENDGAME_DDF_MALFORMED;
            }
            background = 1;
        }
    }
    if (!background) {
        if (why && cap) snprintf(why, cap, "no BACKGROUND");
        return JPT_ENDGAME_DDF_NO_BACKGROUND;
    }
    return JPT_ENDGAME_DDF_OK;
}

const char* jpt_endgame_ddf_name(jpt_endgame_ddf_t result) {
    switch (result) {
    case JPT_ENDGAME_DDF_OK: return "ready";
    case JPT_ENDGAME_DDF_EMPTY: return "empty";
    case JPT_ENDGAME_DDF_BINARY: return "not text";
    case JPT_ENDGAME_DDF_TOO_LARGE: return "larger than 1 MB";
    case JPT_ENDGAME_DDF_NO_BACKGROUND: return "no BACKGROUND";
    case JPT_ENDGAME_DDF_MALFORMED: break;
    }
    return "malformed";
}
