/* Which lifted entries get the ud2 trap when the process does not enforce DEP. No Windows calls. */
#ifndef JPT_GUEST_DEP_H
#define JPT_GUEST_DEP_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define JPT_ENTRY_TRAP_BYTES 2u

/* 1 when the entry at va, one byte before the next entry, may stay untrapped: a `ret` runs the same natively. */
typedef int (*jpt_entry_gives_way_fn)(uint32_t va);

/* The entries (ascending) in [lo, hi) that carry the two trap bytes, none overlapping another. Of two entries a byte
 * apart one stays untrapped: the earlier when gives_way is NULL or says so, else the later. `out` takes at most `count`;
 * *in_range (may be NULL) receives how many entries lie in [lo, hi). Returns how many are planned. */
size_t jpt_entry_trap_plan(const uint32_t* entries, size_t count, uint32_t lo, uint32_t hi, uint32_t* out, size_t* in_range,
                           jpt_entry_gives_way_fn gives_way);

#ifdef __cplusplus
}
#endif

#endif
