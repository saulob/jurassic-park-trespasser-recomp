/* EndGameDDF's name, path and DDF checks. No file is read: every byte string is made here. */
#include "jpt_endgame.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned long g_checks, g_failures;

#define CHECK(c)                                          \
    do {                                                  \
        g_checks++;                                       \
        if (!(c)) {                                       \
            g_failures++;                                 \
            printf("FAILED line %d: %s\n", __LINE__, #c); \
        }                                                 \
    } while (0)

static void test_name(void) {
    char name[JPT_ENDGAME_NAME_MAX];
    CHECK(jpt_endgame_name(NULL, name) == JPT_ENDGAME_NOT_SET && name[0] == 0);
    CHECK(jpt_endgame_name("", name) == JPT_ENDGAME_NOT_SET);
    CHECK(jpt_endgame_name("   ", name) == JPT_ENDGAME_NOT_SET);
    CHECK(jpt_endgame_name("end", name) == JPT_ENDGAME_SET && !strcmp(name, "end"));
    CHECK(jpt_endgame_name("  =end  ", name) == JPT_ENDGAME_SET && !strcmp(name, "end"));
    CHECK(jpt_endgame_name("\"end\"", name) == JPT_ENDGAME_SET && !strcmp(name, "end"));
    CHECK(jpt_endgame_name("End Screen", name) == JPT_ENDGAME_SET && !strcmp(name, "End Screen"));
    CHECK(jpt_endgame_name("menu\\end.ddf", name) == JPT_ENDGAME_INVALID);
    CHECK(jpt_endgame_name("../end", name) == JPT_ENDGAME_INVALID);
    CHECK(jpt_endgame_name("end.", name) == JPT_ENDGAME_INVALID);
    CHECK(jpt_endgame_name("end\n", name) == JPT_ENDGAME_SET && !strcmp(name, "end"));
    CHECK(jpt_endgame_name("012345678901234567890123456789012345678901234567890", name) == JPT_ENDGAME_INVALID);
}

static void test_path(void) {
    char path[JPT_ENDGAME_PATH_MAX];
    CHECK(jpt_endgame_path("end", path) && !strcmp(path, "menu/end.ddf"));
    CHECK(jpt_endgame_path("", path) && !strcmp(path, "menu/.ddf"));
    CHECK(jpt_endgame_path("End Screen", path) && !strcmp(path, "menu/End Screen.ddf"));
}

static void test_ddf(void) {
    const char good[] = "; a comment\r\nBACKGROUND 0 0 320 200 \"\"\r\nUICTRL 1 2 3 4\r\n";
    const char no_background[] = "UICTRL 1 2 3 4\n";
    const char no_numbers[] = "BACKGROUND 0 0 320\n";
    const char zero[] = "BACKGROUND 0 0 0 200\n";
    const char text[] = "not a window\n";
    const char binary[] = "BACKGROUND\0 0 0 320 200\n";
    char why[64];
    char* large = (char*)malloc((1u << 20) + 1u);
    CHECK(jpt_endgame_ddf_check(NULL, 0, why, sizeof why) == JPT_ENDGAME_DDF_EMPTY);
    CHECK(jpt_endgame_ddf_check("", 0, why, sizeof why) == JPT_ENDGAME_DDF_EMPTY);
    CHECK(jpt_endgame_ddf_check(good, sizeof good - 1, why, sizeof why) == JPT_ENDGAME_DDF_OK);
    CHECK(jpt_endgame_ddf_check(no_background, sizeof no_background - 1, why, sizeof why) == JPT_ENDGAME_DDF_NO_BACKGROUND);
    CHECK(jpt_endgame_ddf_check(no_numbers, sizeof no_numbers - 1, why, sizeof why) == JPT_ENDGAME_DDF_MALFORMED);
    CHECK(jpt_endgame_ddf_check(zero, sizeof zero - 1, why, sizeof why) == JPT_ENDGAME_DDF_MALFORMED);
    CHECK(jpt_endgame_ddf_check(text, sizeof text - 1, why, sizeof why) == JPT_ENDGAME_DDF_NO_BACKGROUND);
    CHECK(jpt_endgame_ddf_check(binary, sizeof binary - 1, why, sizeof why) == JPT_ENDGAME_DDF_BINARY);
    if (large) {
        memset(large, 'x', (1u << 20) + 1u);
        CHECK(jpt_endgame_ddf_check(large, (1u << 20) + 1u, why, sizeof why) == JPT_ENDGAME_DDF_TOO_LARGE);
        free(large);
    }
    CHECK(!strcmp(jpt_endgame_ddf_name(JPT_ENDGAME_DDF_OK), "ready"));
    CHECK(!strcmp(jpt_endgame_ddf_name(JPT_ENDGAME_DDF_EMPTY), "empty"));
    CHECK(!strcmp(jpt_endgame_ddf_name(JPT_ENDGAME_DDF_BINARY), "not text"));
    CHECK(!strcmp(jpt_endgame_ddf_name(JPT_ENDGAME_DDF_TOO_LARGE), "larger than 1 MB"));
    CHECK(!strcmp(jpt_endgame_ddf_name(JPT_ENDGAME_DDF_NO_BACKGROUND), "no BACKGROUND"));
    CHECK(!strcmp(jpt_endgame_ddf_name(JPT_ENDGAME_DDF_MALFORMED), "malformed"));
}

int main(void) {
    test_name();
    test_path();
    test_ddf();
    printf("endgame_tests: %lu checks, %lu failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
