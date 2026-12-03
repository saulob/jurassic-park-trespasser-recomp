/* The game's console commands as its own code lays them out, read from the code bytes of each release; and the rules the
 * host's entries of that code apply to a command's text. No guest access: tests run it over the four guest images. */
#ifndef JPT_CONSOLE_CHEATS_POLICY_H
#define JPT_CONSOLE_CHEATS_POLICY_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The command ids of the game's table (gamewnd.cpp's CHEAT_ enum, the same in every release). */
enum {
    CC_BONES,
    CC_INVUL,
    CC_LOC,
    CC_TELE,
    CC_TNEXT,
    CC_GORE,
    CC_IMOUSE,
    CC_WIN,
    CC_SORT,
    CC_WOO,
    CC_BIONICWOMAN,
    CC_DINOS,
    CC_COMMANDS
};

#define CC_HANDLER_BYTES 0x90u
#define CC_PARSER_BYTES 0x90u
#define CC_SORT_WORD 50 /* SORT reads its word into char[50] */
#define CC_BIONIC_SLOW 0.30f

typedef enum { CC_ARG_EBP, CC_ARG_ESI } cc_arg_t;

typedef struct {
    uint32_t parser;  /* ExecuteCheat */
    uint32_t names;   /* its { name, id } table */
    uint32_t count;   /* the table's length */
    uint32_t jumps;   /* the switch's jump table */
    uint32_t exit;    /* the switch's common exit */
    int last_case;    /* the highest command the switch reaches: 11 in 1.0, 10 in 1.1 */
    cc_arg_t arg;     /* the register that holds the text after the command's word, 0 when there is none */
    int null_checked; /* 1.1: GORE, IMOUSE and SORT test that text themselves */
} cc_parser_t;

/* CGameWnd's console key handler (its vtable slot 13): the address of ExecuteCheat it calls for Enter, 0 when the bytes are not it. */
uint32_t cc_handler_parser(const uint8_t* code, size_t n, uint32_t va);
/* 1 when code is ExecuteCheat of 1.0 or 1.1, its layout in out. */
int cc_decode_parser(const uint8_t* code, size_t n, uint32_t va, cc_parser_t* out);
/* 1.0's GORE without a value: the instruction that stores 2 (1.1's rule), 0 when the case is not the expected one. */
uint32_t cc_gore_default(const uint8_t* gore_case, size_t n, uint32_t va);

/* TELE's "%f, %f, %f": 1 with three finite values. */
int cc_tele_position(const char* text, float out[3]);
/* SORT's word fits its buffer and there is one. */
int cc_sort_word_fits(const char* text);
/* BIONICWOMAN: 0.3 from full speed, full speed from anything else. */
float cc_bionic_toggle(float factor);
/* The parser's own match: the word before the first space equals name, case ignored (_strcmpi). */
int cc_command_is(const char* line, const char* name);

#ifdef __cplusplus
}
#endif

#endif
