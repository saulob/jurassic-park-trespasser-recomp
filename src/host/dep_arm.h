/* The ud2 entry traps over a dispatch table: no logging and no host state, so a test can run them over a fake module. */
#ifndef JPT_HOST_DEP_ARM_H
#define JPT_HOST_DEP_ARM_H

#include <stddef.h>

#include "native32.h"

typedef struct {
    size_t entries; /* table entries inside the range */
    size_t planned; /* entries that can carry the two trap bytes */
    size_t armed;   /* entries native32 patched: all of them lifted entries */
} guest_dep_arm_result_t;

/* Patches the entries of `table` inside [lo, hi). 1 when every planned entry is armed and there was one to arm. */
int guest_dep_arm_table(const recomp_dispatch_entry_t* table, uint32_t count, uint32_t lo, uint32_t hi,
                        guest_dep_arm_result_t* out);

#endif
