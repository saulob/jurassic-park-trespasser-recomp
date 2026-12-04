#include "jpt_guest_dep.h"

size_t jpt_entry_trap_plan(const uint32_t* entries, size_t count, uint32_t lo, uint32_t hi, uint32_t* out, size_t* in_range,
                           jpt_entry_gives_way_fn gives_way) {
    size_t kept = 0, inside = 0, from_end = count;
    uint32_t limit = hi;
    if (in_range) *in_range = 0;
    if (!entries || !out || hi <= lo) return 0;
    for (size_t i = 0; i < count; i++)
        if (entries[i] >= lo && entries[i] < hi) inside++;
    while (from_end--) {
        uint32_t va = entries[from_end];
        if (va < lo || va >= limit) continue;
        if (limit - va < JPT_ENTRY_TRAP_BYTES) {
            if (kept && gives_way && !gives_way(va)) {
                out[kept - 1] = va;
                limit = va;
            }
            continue;
        }
        out[kept++] = va;
        limit = va;
    }
    for (size_t a = 0, b = kept; a + 1 < b; a++, b--) {
        uint32_t t = out[a];
        out[a] = out[b - 1];
        out[b - 1] = t;
    }
    if (in_range) *in_range = inside;
    return kept;
}
