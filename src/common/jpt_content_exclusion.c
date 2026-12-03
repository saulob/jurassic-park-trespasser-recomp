#include "jpt_content_exclusion.h"

#include <string.h>

#define NAME_MAX_CHARS 96

/* Lower-case letters and digits only: "TI~Levels", "ti-levels" and "TI Levels.zip" are one name. */
static const char* const k_excluded[] = {
    "cloningfacility",
    "ticlnfcty",
    "tilevels",
    "tilevelsbasepackage",
    "timegajungle",
    "megajungle",
    "tistonepass",
    "stonepass",
    "returntojurassicpark",
    "returntojurassicparkoutdated2013version",
    "rtjp",
    "rtjpreturntojurassicparkoutdated2013version",
    "jurassicparkprimalinstinct",
    "trespasserislasorna",
    "sitec",
};

static int ends_with(const char* text, size_t length, const char* suffix) {
    const size_t n = strlen(suffix);
    if (length < n) return 0;
    for (size_t i = 0; i < n; i++) {
        char c = text[length - n + i];
        if (c >= 'A' && c <= 'Z') c = (char)(c + 'a' - 'A');
        if (c != suffix[i]) return 0;
    }
    return 1;
}

static int normalise(const char* name, size_t length, int id, char* out) {
    static const char* const k_types[] = { ".scn", ".zip", ".7z", ".rar" };
    size_t used = 0;
    for (size_t t = 0; t < sizeof k_types / sizeof k_types[0]; t++)
        if (ends_with(name, length, k_types[t])) {
            length -= strlen(k_types[t]);
            break;
        }
    if (id) {
        size_t digits = 0;
        while (digits < length && name[length - 1 - digits] >= '0' && name[length - 1 - digits] <= '9') digits++;
        if (digits && digits <= 2 && length > digits + 1 && name[length - 1 - digits] == '-') length -= digits + 1;
    }
    for (size_t i = 0; i < length; i++) {
        char c = name[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c + 'a' - 'A');
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))) continue;
        if (used + 1 >= NAME_MAX_CHARS) return 0;
        out[used++] = c;
    }
    out[used] = 0;
    return used != 0;
}

static int listed(const char* normalised) {
    for (size_t i = 0; i < sizeof k_excluded / sizeof k_excluded[0]; i++)
        if (!strcmp(normalised, k_excluded[i])) return 1;
    return 0;
}

static int excluded(const char* name, size_t length, int id) {
    char normalised[NAME_MAX_CHARS];
    return name && normalise(name, length, id, normalised) && listed(normalised);
}

int jpt_content_excluded_name(const char* name) { return name && excluded(name, strlen(name), 0); }

int jpt_content_excluded_id(const char* id) { return id && (excluded(id, strlen(id), 0) || excluded(id, strlen(id), 1)); }

int jpt_content_excluded_path(const char* path) {
    const char* start = path;
    if (!path) return 0;
    for (const char* p = path;; p++) {
        if (*p && *p != '/' && *p != '\\') continue;
        if (p > start && excluded(start, (size_t)(p - start), 0)) return 1;
        if (!*p) return 0;
        start = p + 1;
    }
}

int jpt_content_scene_pattern(const char* pattern) { return pattern && ends_with(pattern, strlen(pattern), ".scn"); }
